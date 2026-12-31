#ifndef FREEPSD_MACHINE_FRAME_H
#define FREEPSD_MACHINE_FRAME_H

#include "mmu.h"
#include "x86.h"

static inline int frame_user(const struct trapframe *tf) {
  return (tf->cs & 3) == DPL_USER;
}

static inline uintptr_t frame_pc(const struct trapframe *tf) { return tf->rip; }
static inline size_t frame_callno(const struct trapframe *tf) { return tf->rax; }

static inline void frame_args(const struct trapframe *tf, register_t args[6]) {
  args[0] = tf->rdi;
  args[1] = tf->rsi;
  args[2] = tf->rdx;
  args[3] = tf->rcx;
  args[4] = tf->r8;
  args[5] = tf->r9;
}

static inline void frame_result(struct trapframe *tf, register_t value, int error) {
  tf->rax = error ? (uint64_t)error : (uint64_t)value;
  if (error)
    tf->rflags |= FL_CF;
  else
    tf->rflags &= ~FL_CF;
}

#endif
