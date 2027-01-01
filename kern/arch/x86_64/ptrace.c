#include "defs.h"
#include "memlayout.h"
#include "proc.h"
#include "ptrace_mach.h"

#define RFL_USER 0x00254dd5

_Static_assert(sizeof(struct fnu_fpregs) == sizeof(struct fxsave), "ptrace FPU ABI");

static void regs_of(const struct trapframe *tf, struct fnu_regs *out) {
  out->rax = tf->rax, out->rbx = tf->rbx, out->rcx = tf->rcx;
  out->rdx = tf->rdx, out->rbp = tf->rbp, out->rsi = tf->rsi;
  out->rdi = tf->rdi, out->r8 = tf->r8, out->r9 = tf->r9;
  out->r10 = tf->r10, out->r11 = tf->r11, out->r12 = tf->r12;
  out->r13 = tf->r13, out->r14 = tf->r14, out->r15 = tf->r15;
  out->rip = tf->rip, out->rflags = tf->rflags, out->rsp = tf->rsp;
  out->cs = tf->cs, out->ss = tf->ss;
}

static int regs_to(struct trapframe *tf, const struct fnu_regs *in) {
  if (in->rip >= USERTOP)
    return -1;
  tf->rax = in->rax, tf->rbx = in->rbx, tf->rcx = in->rcx;
  tf->rdx = in->rdx, tf->rbp = in->rbp, tf->rsi = in->rsi;
  tf->rdi = in->rdi, tf->r8 = in->r8, tf->r9 = in->r9;
  tf->r10 = in->r10, tf->r11 = in->r11, tf->r12 = in->r12;
  tf->r13 = in->r13, tf->r14 = in->r14, tf->r15 = in->r15;
  tf->rip = in->rip;
  tf->rsp = in->rsp;
  tf->rflags = (tf->rflags & ~(uint64_t)RFL_USER) |
               (in->rflags & (uint64_t)RFL_USER) | FL_IF;
  return 0;
}

void ptrace_set_pc(struct proc *t, uintptr_t addr) { t->tf->rip = addr; }

int ptrace_step(struct proc *t, int enable) {
  if (enable)
    t->tf->rflags |= FL_TF;
  else
    t->tf->rflags &= ~FL_TF;
  return 0;
}

void ptrace_clear(struct proc *t) {
  ptrace_step(t, 0);
  t->md.dbactive = 0;
}

int ptrace_registers(struct proc *me, struct proc *t, int request, uintptr_t addr) {
  struct fnu_regs regs;
  char iobuf[sizeof(t->md.fpu.data)] __aligned(16);
  int error = 0;

  switch (request) {
  case FNU_PT_GETREGS:
    regs_of(t->tf, &regs);
    if (copyout(me->p_p->pgdir, addr, &regs, sizeof(regs)) < 0)
      error = FNU_ERR_FAULT;
    break;

  case FNU_PT_SETREGS:
    if (copyin(me->p_p->pgdir, &regs, addr, sizeof(regs)) < 0)
      error = FNU_ERR_FAULT;
    else if (regs_to(t->tf, &regs) < 0)
      error = FNU_ERR_INVALID;
    break;

  case FNU_PT_GETFPREGS:
    if (copyout(me->p_p->pgdir, addr, t->md.fpu.data, sizeof(t->md.fpu.data)) < 0)
      error = FNU_ERR_FAULT;
    break;

  case FNU_PT_SETFPREGS:
    if (copyin(me->p_p->pgdir, iobuf, addr, sizeof(t->md.fpu.data)) < 0)
      error = FNU_ERR_FAULT;
    else if ((*(uint32_t *)(iobuf + 24) & 0xffff0000u) != 0)
      error = FNU_ERR_INVALID;
    else
      memmove(t->md.fpu.data, iobuf, sizeof(t->md.fpu.data));
    break;

  case FNU_PT_GETDBREGS: {
    struct fnu_dbregs db;
    memmove(db.dr, t->md.dbregs, sizeof(db.dr));
    if (copyout(me->p_p->pgdir, addr, &db, sizeof(db)) < 0)
      error = FNU_ERR_FAULT;
    break;
  }

  case FNU_PT_SETDBREGS: {
    struct fnu_dbregs db;
    int i;
    if (copyin(me->p_p->pgdir, &db, addr, sizeof(db)) < 0) {
      error = FNU_ERR_FAULT;
      break;
    }
    for (i = 0; i < 4; i++)
      if (db.dr[i] >= USERTOP) {
        error = FNU_ERR_INVALID;
        break;
      }
    if (error != 0)
      break;
    for (i = 0; i < 4; i++)
      t->md.dbregs[i] = db.dr[i];
    t->md.dbregs[6] = 0;
    t->md.dbregs[7] = db.dr[7] & 0xffff0055ull;
    t->md.dbactive = (t->md.dbregs[7] & 0x55) != 0;
    break;
  }

  default:
    return FNU_ERR_INVALID;
  }
  return error;
}
