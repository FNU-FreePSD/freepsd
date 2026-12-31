// SIGNALS

#include "inc/signal.h"
#include "proc.h"
#include "defs.h"
#include "memlayout.h"
#include "mmu.h"
#include "param.h"
#include "mutex.h"
#include "trap.h"
#include "x86.h"

#include "signal_frame.h"

extern char sigcode[], sigcoderet[], esigcode[];

#define OFFSET(t, m) __offsetof(t, m)

_Static_assert(sizeof(struct trapframe) == OFFSET(struct fnu_sigcontext, mask),
               "sigcontext must begin with a trapframe");
_Static_assert(OFFSET(struct fnu_sigcontext, rdi) == OFFSET(struct trapframe, rdi),
               "sigcontext register order");
_Static_assert(OFFSET(struct fnu_sigcontext, rip) == OFFSET(struct trapframe, rip),
               "sigcontext register order");
_Static_assert(OFFSET(struct fnu_sigcontext, rsp) == OFFSET(struct trapframe, rsp),
               "sigcontext register order");
_Static_assert(OFFSET(struct fnu_sigframe, sc) == 24, "sigtramp.S SIGF_SC");

#define RFL_TF 0x00000100
#define RFL_DF 0x00000400
#define RFL_USER 0x00254dd5

int sigcode_map(pte_t *pgdir, uintptr_t va) {
  return map_sigcode(pgdir, va, sigcode, (uint)(esigcode - sigcode));
}

void sigcode_attach(struct proc *p, uintptr_t va) {
  p->p_p->sigcode = va;
  p->p_p->sigcoderet = va + (uintptr_t)(sigcoderet - sigcode);
}

// build the frame
int sendsig(struct proc *p, struct trapframe *tf,
                   const struct fnu_sigact *act, int sig, const struct fnu_siginfo *si,
                   uint64_t returnmask) {
  struct fnu_sigframe sf;
  uintptr_t sp;

  memset(&sf, 0, sizeof sf);
  sf.si = *si;
  memmove(&sf.sc.rax, tf, sizeof(struct trapframe));
  sf.sc.mask = returnmask;
  sf.sc.sig = sig;

  if ((p->p_p->sigonstack & FNU_SIGBIT(sig)) != 0 &&
      (p->sigstk.flags & (FNU_SIGSTACK_OFF | FNU_SIGSTACK_INUSE)) == 0 &&
      p->sigstk.size >= sizeof sf + FNU_FPSTATE_SIZE + 32) {
    sp = p->sigstk.base + p->sigstk.size;
    p->sigstk.flags |= FNU_SIGSTACK_INUSE;
  } else {
    sp = tf->rsp - 128;
  }
  sp = (sp - FNU_FPSTATE_SIZE) & ~(uintptr_t)15;
  sf.sc.fpstate = sp;
  sp = (sp - sizeof sf) & ~(uintptr_t)15;
  if (uva_range_ok(p->p_p->pgdir, sp, sf.sc.fpstate + FNU_FPSTATE_SIZE - sp) < 0)
    return -1;
  sf.sc.cookie = (sp + OFFSET(struct fnu_sigframe, sc)) ^ p->p_p->sigcookie;
  if (copyout(p->p_p->pgdir, sp, &sf, sizeof sf) < 0)
    return -1;
  fpusave(&p->md.fpu);
  if (copyout(p->p_p->pgdir, sf.sc.fpstate, p->md.fpu.data, sizeof p->md.fpu.data) < 0)
    return -1;
  fpureset(&p->md.fpu);

  tf->rsp = sp;
  tf->rax = act->handler;
  tf->rdi = (uint64_t)sig;
  tf->rsi = sp + OFFSET(struct fnu_sigframe, si);
  tf->rdx = sp + OFFSET(struct fnu_sigframe, sc);
  tf->rip = p->p_p->sigcode;
  tf->rflags &= ~(uint64_t)(RFL_TF | RFL_DF);
  return 0;
}

int kern_sigreturn(uintptr_t scp) {
  struct proc *p = curproc;
  struct trapframe *tf = p->tf;
  struct fnu_sigcontext sc;

  if (p->p_p->sigcoderet == 0 || tf->rip != p->p_p->sigcoderet)
    exit_signal(FNU_SIG_ILLEGAL);
  if ((scp & 7) != 0 || uva_range_ok(p->p_p->pgdir, scp, sizeof sc) < 0)
    exit_signal(FNU_SIG_ILLEGAL);
  if (copyin(p->p_p->pgdir, &sc, scp, sizeof sc) < 0)
    exit_signal(FNU_SIG_ILLEGAL);
  if (sc.cookie != ((uint64_t)scp ^ p->p_p->sigcookie))
    exit_signal(FNU_SIG_ILLEGAL);
  {
    uint64_t spent = 0;

    copyout(p->p_p->pgdir, scp + OFFSET(struct fnu_sigcontext, cookie), &spent,
            sizeof(spent));
  }

  // iretq faults in the kernel on a bad cs, ss or rip
  if (sc.cs != ((SEG_UCODE << 3) | DPL_USER) || sc.ss != ((SEG_UDATA << 3) | DPL_USER) ||
      sc.rip >= USERTOP)
    exit_signal(FNU_SIG_ILLEGAL);

  if ((sc.fpstate & 15) != 0 ||
      uva_range_ok(p->p_p->pgdir, (uintptr_t)sc.fpstate, FNU_FPSTATE_SIZE) < 0 ||
      copyin(p->p_p->pgdir, p->md.fpu.data, (uintptr_t)sc.fpstate,
             sizeof p->md.fpu.data) < 0 ||
      (*(uint32_t *)(p->md.fpu.data + 24) & 0xffff0000u) != 0)
    exit_signal(FNU_SIG_ILLEGAL);
  fpurestore(&p->md.fpu);

  memmove(tf, &sc.rax, sizeof(struct trapframe));
  tf->rflags = (sc.rflags & RFL_USER) | FL_IF | 0x2;
  tf->trapno = T_SYSCALL;
  tf->err = 0;

  p->sig_mask = sc.mask & ~FNU_SIG_UNCATCHABLE;
  p->sigstk.flags &= ~FNU_SIGSTACK_INUSE;
  return CALL_JUSTRETURN;
}

// CALL_RESTART
void sig_restart_call(struct proc *p, struct trapframe *tf, int sig) {
  if (!p->sig_restart || tf->trapno != T_SYSCALL || !(tf->rflags & FL_CF) ||
      tf->rax != FNU_ERR_INTERRUPTED)
    return;
  if (sig != 0 && !(p->p_p->sig_act[sig].flags & FNU_SIGACT_RESTART))
    return;
  tf->rip -= 2;
  tf->rax = p->sig_callno;
}

static int fpu_why(int simd) {
  static const int why[] = {FNU_FAULT_FLTINV, FNU_FAULT_FLTRES, FNU_FAULT_FLTDIV,
                            FNU_FAULT_FLTOVF, FNU_FAULT_FLTUND, FNU_FAULT_FLTRES,
                            FNU_FAULT_FLTINV};
  uint32_t status;
  uint16_t sw;
  int i;

  if (simd) {
    __asm __volatile("stmxcsr %0" : "=m"(status));
  } else {
    __asm __volatile("fnstsw %0" : "=m"(sw));
    status = sw;
  }
  for (i = 0; i < (int)(sizeof(why) / sizeof(why[0])); i++)
    if (status & (1u << i))
      return why[i];
  return FNU_FAULT_FLTINV;
}

// pferr is what vm_fault said
int sig_for_trap(struct proc *p, const struct trapframe *tf, uintptr_t fva,
                 int pferr, int *why) {
  switch (tf->trapno) {
  case T_DIVIDE: *why = FNU_FAULT_INTDIV; return FNU_SIG_ARITH;
  case T_OFLOW: *why = FNU_FAULT_INTOVF; return FNU_SIG_ARITH;
  case T_BOUND: *why = FNU_FAULT_FLTSUB; return FNU_SIG_ARITH;
  case T_FPERR: *why = fpu_why(0); return FNU_SIG_ARITH;
  case T_SIMDERR: *why = fpu_why(1); return FNU_SIG_ARITH;
  case T_DEBUG:
  case T_BRKPT: *why = FNU_FAULT_BREAK; return FNU_SIG_BREAK;
  case T_ILLOP: *why = FNU_FAULT_PRIVOP; return FNU_SIG_ILLEGAL;
  case T_DEVNOTAVAIL: *why = FNU_FAULT_COPROC; return FNU_SIG_ILLEGAL;
  case T_ALIGN: *why = FNU_FAULT_ALIGN; return FNU_SIG_BUS;
  case T_TSS: *why = FNU_FAULT_OBJECT; return FNU_SIG_BUS;
  case T_PGFLT:
    if (pferr == FNU_ERR_IO) {
      *why = FNU_FAULT_OBJECT;
      return FNU_SIG_BUS;
    }
    if (pferr == FNU_ERR_NOMEMORY) {
      printf("uvm: pid %d (%s), uid %u killed: out of swap\n", p->p_p->pid,
             p->p_p->name, p->p_p->uid);
      *why = 0;
      return FNU_SIG_KILL;
    }
    *why = pferr == FNU_ERR_DENIED || vm_holds(p, fva) ? FNU_FAULT_ACCESS
                                                       : FNU_FAULT_UNMAPPED;
    return FNU_SIG_MEMORY;
  default: *why = FNU_FAULT_UNMAPPED; return FNU_SIG_MEMORY;
  }
}
