#pragma once
#include "inc/syscall.h"
#include <machine/mmu.h>
static inline int frame_user(const struct trapframe *tf) { return !(tf->status & 256); }
static inline uintptr_t frame_pc(const struct trapframe *tf) { return tf->pc; }
static inline size_t frame_callno(const struct trapframe *tf) { return tf->x[17]; }
static inline void frame_args(const struct trapframe *tf, register_t args[6]) {
  for (int i = 0; i < 6; i++)
    args[i] = tf->x[10 + i];
}
static inline void frame_result(struct trapframe *tf, register_t value, int error) {
  if (!error && tf->x[17] == SYS_exec)
    return;
  tf->x[10] = error ? -error : value;
}
