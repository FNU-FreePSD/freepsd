#include "defs.h"
#include "proc.h"
#include "sched.h"
#include "trap_dispatch.h"

volatile uint64_t ticks;

void trap_syscall(struct trapframe *frame) {
  struct proc *self = curproc;

  if (self->killed) {
    exit();
  }
  /* FNU_PT_SYSCALL */
  if (self->p_p->traced && self->p_p->pt_syscall) {
    self->p_p->pt_report = FNU_PTRACE_SCE;
    self->p_p->pt_other = 0;
    sig_post(self, FNU_SIG_BREAK, 0);
    sig_deliver(frame);
    if (self->killed)
      exit();
    if (self->p_p->pt_emu)
      self->p_p->pt_emu = 0;
    else
      syscall();
    if (self->p_p->traced && self->p_p->pt_syscall) {
      self->p_p->pt_report = FNU_PTRACE_SCX;
      sig_post(self, FNU_SIG_BREAK, 0);
    }
  } else {
    syscall();
  }
  if (curproc->killed) {
    exit();
  }
  sched_userret(self);
  if (sched_wanted())
    yield(0);
  sig_deliver(frame);
}

void trap_return(struct trapframe *frame, int user, int interruptible) {
  if (curproc && curproc->killed && user) {
    exit();
  }

  /* never inside a spin lock */
  if (curproc != 0 && user)
    sched_userret(curproc);
  if (curproc && curproc->state == RUNNING && sched_wanted() &&
      (user || interruptible))
    yield(0);

  if (curproc && curproc->killed && user) {
    exit();
  }

  sig_deliver(frame);
}
