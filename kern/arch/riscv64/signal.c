#include "defs.h"
#include "proc.h"
#include "memlayout.h"
#include "signal_frame.h"

extern char sigcode[], sigcoderet[], esigcode[];
_Static_assert(__offsetof(struct fnu_sigframe, sc) == 24, "signal trampoline");
_Static_assert(__offsetof(struct trapframe, status) == sizeof(struct fnu_regs), "registers");

int sigcode_map(pte_t *pgdir, uintptr_t va) {
  char *mem = page_alloc_optional();
  if (!mem)
    return -1;
  memset(mem, 0, PGSIZE);
  memcpy(mem, sigcode, esigcode - sigcode);
  if (hat_memload(pgdir, va, mem, FNU_MEM_READ | FNU_MEM_EXEC)) {
    page_free(mem);
    return -1;
  }
  return 0;
}
void sigcode_attach(struct proc *p, uintptr_t va) {
  p->p_p->sigcode = va;
  p->p_p->sigcoderet = va + (sigcoderet - sigcode);
}

int sendsig(struct proc *p, struct trapframe *tf, const struct fnu_sigact *act,
            int sig, const struct fnu_siginfo *si, uint64_t mask) {
  struct fnu_sigframe sf;
  uintptr_t sp = tf->x[2];
  memset(&sf, 0, sizeof(sf));
  sf.si = *si;
  if ((p->p_p->sigonstack & FNU_SIGBIT(sig)) &&
      !(p->sigstk.flags & (FNU_SIGSTACK_OFF | FNU_SIGSTACK_INUSE))) {
    sp = p->sigstk.base + p->sigstk.size;
    p->sigstk.flags |= FNU_SIGSTACK_INUSE;
  }
  sp = (sp - FNU_FPSTATE_SIZE) & ~(uintptr_t)15;
  sf.sc.fpstate = sp;
  sp = (sp - sizeof(sf)) & ~(uintptr_t)15;
  memcpy(&sf.sc.regs, tf, sizeof(sf.sc.regs));
  sf.sc.mask = mask;
  uintptr_t sc = sp + __offsetof(struct fnu_sigframe, sc);
  sf.sc.cookie = sc ^ p->p_p->sigcookie;
  if (uva_range_ok(p->p_p->pgdir, sp, sf.sc.fpstate + FNU_FPSTATE_SIZE - sp) < 0)
    return -1;
  if (copyout(p->p_p->pgdir, sp, &sf, sizeof(sf)))
    return -1;
  fpusave(&p->md.fpu);
  if (copyout(p->p_p->pgdir, sf.sc.fpstate, &p->md.fpu, sizeof(p->md.fpu)))
    return -1;
  fpureset(&p->md.fpu);
  tf->x[2] = sp;
  tf->x[5] = act->handler;
  tf->x[10] = sig;
  tf->x[11] = sp;
  tf->x[12] = sc;
  tf->pc = p->p_p->sigcode;
  return 0;
}

int kern_sigreturn(uintptr_t addr) {
  struct proc *p = curproc;
  struct fnu_sigcontext sc;
  uint64_t zero = 0;
  if (p->tf->pc != p->p_p->sigcoderet || (addr & 7) ||
      copyin(p->p_p->pgdir, &sc, addr, sizeof(sc)) ||
      sc.cookie != (addr ^ p->p_p->sigcookie) || sc.regs.pc >= USERTOP ||
      (sc.regs.pc & 1) || sc.regs.x[2] > USERTOP ||
      (sc.fpstate & 15) ||
      uva_range_ok(p->p_p->pgdir, (uintptr_t)sc.fpstate, FNU_FPSTATE_SIZE) < 0 ||
      copyin(p->p_p->pgdir, &p->md.fpu, (uintptr_t)sc.fpstate,
             sizeof(p->md.fpu)) ||
      copyout(p->p_p->pgdir, addr + __offsetof(struct fnu_sigcontext, cookie),
              &zero, sizeof(zero)))
    exit_signal(FNU_SIG_ILLEGAL);
  fpurestore(&p->md.fpu);
  memcpy(p->tf, &sc.regs, sizeof(sc.regs));
  p->tf->status = 32 | 0x2000;
  p->sig_mask = sc.mask & ~FNU_SIG_UNCATCHABLE;
  p->sigstk.flags &= ~FNU_SIGSTACK_INUSE;
  return CALL_JUSTRETURN;
}

void sig_restart_call(struct proc *p, struct trapframe *tf, int sig) {
  if (p->sig_restart && tf->x[10] == (ulong)-FNU_ERR_INTERRUPTED &&
      (!sig || (p->p_p->sig_act[sig].flags & FNU_SIGACT_RESTART))) {
    tf->pc -= 4;
    tf->x[10] = p->md.call_arg;
  }
}
