#include "defs.h"
#include "proc.h"
#include "context.h"
#include "memlayout.h"
#include "x86.h"

extern void trapret(void);

static struct cpu_info *cpu_by_apicid(void) {
  uint32_t apicid = (uint32_t)lapicid();
  int i;

  for (i = 0; i < ncpus; i++) {
    if (cpus[i].apicid == apicid)
      return &cpus[i];
  }
  panic("unknown apicid\n");
}

// per-cpu state at %gs
static int percpu_via_gs;

void percpu_attach(void) {
  struct cpu_info *c = cpu_by_apicid();

  c->self = c;
  wrmsr(MSR_GS_BASE, (uint64_t)(uintptr_t)c);
  wrmsr(MSR_KERNEL_GS_BASE, 0);
  percpu_via_gs = 1;
}

// interrupts off
struct cpu_info *curcpu(void) {
  struct cpu_info *c;

  if (readeflags() & FL_IF)
    panic("curcpu called with interrupts enabled");

  if (percpu_via_gs) {
    __asm __volatile("movq %%gs:0, %0" : "=r"(c));
    return c;
  }
  return cpu_by_apicid();
}

void context_entry(struct proc *p, void (*entry)(void)) {
  p->context->rip = (uintptr_t)entry;
}

void context_stack(struct proc *p, void (*entry)(void)) {
  char *sp = p->kstack + KSTACKSIZE;
  sp -= sizeof *p->tf;
  p->tf = (struct trapframe *)sp;
  sp -= sizeof(uintptr_t);
  *((uintptr_t *)sp) = (uintptr_t)trapret;
  sp -= sizeof *p->context;
  p->context = (struct context *)sp;
  memset(p->context, 0, sizeof *p->context);
  context_entry(p, entry);
}

void context_init_user(struct proc *p, void (*entry)(void)) {
  memset(p->tf, 0, sizeof(*p->tf));
  p->tf->cs = (SEG_UCODE << 3) | DPL_USER;
  p->tf->ss = (SEG_UDATA << 3) | DPL_USER;
  p->tf->rflags = FL_IF;
  context_entry(p, entry);
}

void context_fork(struct proc *np, struct proc *parent) {
  np->md.tcb = parent->md.tcb;
  *np->tf = *parent->tf;
  fpusave(&parent->md.fpu);
  np->md.fpu = parent->md.fpu;

  np->tf->rax = 0;
  np->tf->rflags &= ~FL_CF;
}

void context_clean(struct proc *p) { fpuclean(&p->md.fpu); }

int context_set_tcb(struct proc *p, uintptr_t tcb) {
  if (tcb >= USERTOP)
    return FNU_ERR_INVALID;
  p->md.tcb = tcb;
  wrmsr(MSR_FS_BASE, tcb);
  return 0;
}

int context_thread_stack(pte_t *pgdir, const struct fnu_thread_start *st,
                         uintptr_t *sp) {
  uintptr_t zero = 0;

  *sp = (st->stack & ~(uintptr_t)(FNU_STACK_ALIGN - 1)) - sizeof(zero);
  return copyout(pgdir, *sp, &zero, sizeof(zero));
}

void context_thread(struct proc *p, struct proc *parent,
                    const struct fnu_thread_start *st, uintptr_t sp) {
  p->md.tcb = st->tcb;
  *p->tf = *parent->tf;
  p->tf->rip = st->entry;
  p->tf->rdi = st->arg;
  p->tf->rsp = sp;
  p->tf->rax = 0;
  p->tf->rflags = FL_IF;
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
  p->tf->rip = entry;
  p->tf->rsp = sp;
  p->md.tcb = 0;
  wrmsr(MSR_FS_BASE, 0);
  fpureset(&p->md.fpu);
}

void context_clear_step(struct proc *p) {
  p->tf->rflags &= ~FL_TF;
}

void context_activate(struct proc *p) {
  tss_kstack(p);
  hat_switch(p->p_p->pgdir);
  wrmsr(MSR_FS_BASE, p->md.tcb);
}

void context_restore(struct cpu_info *c, struct proc *p) {
  fpurestore(&p->md.fpu);
  if (p->md.dbactive)
    dbregs_load(p->md.dbregs);
  else if (c->dbloaded)
    dbregs_clear();
  c->dbloaded = p->md.dbactive;
}

void context_deactivate(struct proc *p) {
  fpusave(&p->md.fpu);
  hat_switch(kernel_pgdir);
}

void cpu_notify(struct cpu_info *c) {
  lapic_notify(c->apicid);
}

// TOPOLOGY
static int log2up(uint32_t n) {
  int s = 0;

  while ((1u << s) < n)
    s++;
  return s;
}

static int smt_shift(void) {
  uint32_t a, b, c, d, max, emax, logical, vendor;

  cpuid_count(0, 0, &max, &vendor, &c, &d);
  if (max >= 0xb) {
    cpuid_count(0xb, 0, &a, &b, &c, &d);
    if ((b & 0xffff) != 0 && ((c >> 8) & 0xff) == 1)
      return (int)(a & 0x1f);
  }
  cpuid_count(0x80000000, 0, &emax, &b, &c, &d);
  // AuthenticAMD, HygonGenuine
  if (emax >= 0x8000001e && (vendor == 0x68747541 || vendor == 0x6f677948)) {
    cpuid_count(0x8000001e, 0, &a, &b, &c, &d);
    return log2up(((b >> 8) & 0xff) + 1);
  }
  cpuid_count(1, 0, &a, &b, &c, &d);
  if (!(d & (1u << 28)))
    return 0;
  logical = (b >> 16) & 0xff;
  if (max >= 4) {
    cpuid_count(4, 0, &a, &b, &c, &d);
    logical /= ((a >> 26) & 0x3f) + 1;
  }
  return log2up(logical);
}

static int core_shift;

void cpu_topology_init(void) { core_shift = smt_shift(); }

int cpu_same_core(const struct cpu_info *a, const struct cpu_info *b) {
  return (a->apicid >> core_shift) == (b->apicid >> core_shift);
}
