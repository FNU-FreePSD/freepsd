#include "inc/syscall.h"
#include "defs.h"
#include "proc.h"
#include "context.h"
#include "memlayout.h"
#include "trap_dispatch.h"
#include "signal_frame.h"
#include <machine/cpu.h>
#include <machine/frame.h>
#include <machine/pte.h>
#include "rv.h"
#include "ptrace_mach.h"

struct cpu_info cpus[MAXCPU];
int ncpus = 1;
extern void rv_first(void);
_Static_assert(sizeof(struct trapframe) == 272, "trap.S frame");
_Static_assert(sizeof(struct context) == 112, "swtch frame");

void cpu_topology_init(void) { cpus[0].started = 1; }
int cpu_same_core(const struct cpu_info *a, const struct cpu_info *b) { return a == b; }
void cpu_idle(volatile int *watch) {
  if (!*watch)
    cpu_halt();
}

void context_entry(struct proc *p, void (*entry)(void)) {
  p->context->ra = (uintptr_t)rv_first;
  p->context->s[0] = (uintptr_t)entry;
}
void context_stack(struct proc *p, void (*entry)(void)) {
  p->tf = (trapframe_t *)(p->kstack + KSTACKSIZE - 16) - 1;
  p->context = (struct context *)p->tf - 1;
  memset(p->context, 0, sizeof(*p->context));
  context_entry(p, entry);
}
void context_init_user(struct proc *p, void (*entry)(void)) {
  memset(p->tf, 0, sizeof(*p->tf));
  p->tf->status = 32 | 0x2000;
  memset(&p->md.fpu, 0, sizeof(p->md.fpu));
  context_entry(p, entry);
}
void context_fork(struct proc *np, struct proc *parent) {
  *np->tf = *parent->tf;
  np->tf->x[10] = 0;
  fpusave(&parent->md.fpu);
  np->md.fpu = parent->md.fpu;
}
void context_clean(struct proc *p) { fpuclean(&p->md.fpu); }
void context_clear_step(struct proc *p) { (void)p; }
int context_set_tcb(struct proc *p, uintptr_t tcb) {
  if (tcb >= USERTOP)
    return FNU_ERR_INVALID;
  p->tf->x[4] = tcb;
  return 0;
}
int context_thread_stack(pte_t *pgdir, const struct fnu_thread_start *st, uintptr_t *sp) {
  (void)pgdir;
  *sp = st->stack & ~(uintptr_t)(FNU_STACK_ALIGN - 1);
  return 0;
}
void context_thread(struct proc *p, struct proc *parent,
                    const struct fnu_thread_start *st, uintptr_t sp) {
  *p->tf = *parent->tf;
  p->tf->pc = st->entry;
  p->tf->x[2] = sp;
  p->tf->x[4] = st->tcb;
  p->tf->x[10] = st->arg;
  fpusave(&parent->md.fpu);
  p->md.fpu = parent->md.fpu;
}
/* crt0 expects a dummy return address followed by argc, argv and envp. */
int context_exec_stack(struct proc *p, int argc, uintptr_t argv, uintptr_t envp,
                       uintptr_t *sp) {
  uintptr_t head[] = {~(uintptr_t)0, (uintptr_t)argc, argv, envp};

  _Static_assert(nitems(head) == FNU_STACK_HEADER_WORDS, "initial stack ABI");
  *sp = argv - sizeof(head);
  return copyout(p->p_p->pgdir, *sp, head, sizeof(head));
}
void context_exec(struct proc *p, uintptr_t entry, uintptr_t sp) {
  rv_db_remove();
  p->md.db_access = p->md.db_hit = 0;
  p->tf->pc = entry;
  p->tf->x[2] = sp;
  p->tf->status = 32 | 0x2000;
  fpureset(&p->md.fpu);
}
void context_activate(struct proc *p) {
  // User traps recover kernel tp from the slot above the saved frame.
  *(struct cpu_info **)(p->kstack + KSTACKSIZE - 16) = curcpu();
  hat_switch(p->p_p->pgdir);
}
void context_restore(struct cpu_info *c, struct proc *p) {
  (void)c;
  rv_db_restore(p);
  fpurestore(&p->md.fpu);
}
void context_deactivate(struct proc *p) {
  rv_db_remove();
  fpusave(&p->md.fpu);
  hat_switch(kernel_pgdir);
}

void rv_dispatch(struct trapframe *tf, ulong cause, uintptr_t addr) {
  int user = frame_user(tf);
  if (cause == ((1UL << 63) | 1)) {
    __asm__ volatile("csrci sip, 2" ::: "memory");
    if (user)
      trap_return(tf, 1, 0);
    return;
  }
  if (cause == ((1UL << 63) | 9)) {
    plic_dispatch();
    if (user)
      trap_return(tf, 1, 0);
    return;
  }
  if (cause == ((1UL << 63) | 5)) {
    timer_arm();
    hardclock(user);
    if (user)
      trap_return(tf, 1, 0);
    return;
  }
  if (!user)
    panic("supervisor trap %lx pc=%lx address=%lx", cause, tf->pc, addr);
  struct proc *p = curproc;
  // Consume the hart-local trigger before allowing a scheduler migration.
  int db_hit = cause == 3 && tf->pc != p->md.step_pc && rv_db_hit(p, addr);
  cpu_intr_enable();
  if (cause == 8) {
    tf->pc += 4;
    p->md.call_arg = tf->x[10];
    int step = p->md.step_syscall;
    p->md.step_syscall = 0;
    trap_syscall(tf);
    if (step && p->p_p->traced) {
      sig_post(p, FNU_SIG_BREAK, 0);
      sig_deliver(tf);
    }
    return;
  }
  int error = FNU_ERR_FAULT;
  if (cause == 12 || cause == 13 || cause == 15) {
    error = vm_fault(p, addr, cause == 15);
    if (!error) {
      pte_t *slot = hat_pte(p->p_p->pgdir, (void *)addr, 0);
      if (slot && pte_present(*slot) && pte_user(*slot) &&
          (*slot & (cause == 12 ? X : cause == 15 ? W : R))) {
        tlb_flush_local();
        if (cause == 12)
          __asm__ volatile("fence.i" ::: "memory");
        trap_return(tf, 1, 0);
        return;
      }
    }
  }
  if (db_hit) {
    if (p->p_p->traced)
      sig_post(p, FNU_SIG_BREAK, 0);
    trap_return(tf, 1, 0);
    return;
  }
  if (p->md.step_pc) {
    int hit = cause == 3 && p->md.step_pc == tf->pc;
    ptrace_clear(p);
    if (hit) {
      if (p->p_p->traced)
        sig_post(p, FNU_SIG_BREAK, 0);
      trap_return(tf, 1, 0);
      return;
    }
  }
  if (cause == 2)
    trapsignal(p, FNU_SIG_ILLEGAL, FNU_FAULT_PRIVOP, tf->pc);
  else if (cause == 3)
    trapsignal(p, FNU_SIG_BREAK, FNU_FAULT_BREAK, tf->pc);
  else if (cause == 0 || cause == 4 || cause == 6)
    trapsignal(p, FNU_SIG_BUS, FNU_FAULT_ALIGN, addr);
  else if (error == FNU_ERR_IO)
    trapsignal(p, FNU_SIG_BUS, FNU_FAULT_OBJECT, addr);
  else if (error == FNU_ERR_NOMEMORY)
    trapsignal(p, FNU_SIG_KILL, 0, addr);
  else
    trapsignal(p, FNU_SIG_MEMORY, error == FNU_ERR_DENIED || vm_holds(p, addr)
               ? FNU_FAULT_ACCESS : FNU_FAULT_UNMAPPED, addr);
  trap_return(tf, 1, 0);
}
