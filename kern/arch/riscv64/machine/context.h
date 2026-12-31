#ifndef FREEPSD_MACHINE_CONTEXT_H
#define FREEPSD_MACHINE_CONTEXT_H

#include "param.h"
#include "mmu.h"
#include "fpu.h"
struct machine_thread {
  uint64_t call_arg;
  struct savefpu fpu;
};

struct cpu_info {
  struct context *scheduler;
  volatile uint started;
  int spinlock_count;
  int spinlock_intr;
  struct proc *proc;
  int upri; // NULLPRI for none
  volatile int resched;
  volatile int slicedown;
  int notifying;
  uint64_t notify[MAXCPU / 64]; // sent when the last spin lock goes
  volatile int idle;
  uintptr_t onfault;
  uint64_t ticks_busy, ticks_idle;
  uint64_t pcputicks;
  char *apstack;
  char *ist;
  volatile int park;
  volatile int parked;
  volatile int halted;
};

extern struct cpu_info cpus[MAXCPU];
extern int ncpus;

struct context {
  uint64_t ra, s[12], pad;
};

static inline uint atomic_fetchadd_int(volatile uint *p, uint v) {
  return __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST);
}
#endif
