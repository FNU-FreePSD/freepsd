#ifndef FREEPSD_MACHINE_CONTEXT_H
#define FREEPSD_MACHINE_CONTEXT_H

#include "param.h"
#include "mmu.h"
#include "x86.h"
#include "fpu.h"

struct machine_thread {
  struct fxsave fpu;
  uint64_t tcb;
  uint64_t dbregs[8];
  int dbactive;
};

struct cpu_info {
  struct cpu_info *self;
  uint32_t apicid;
  int ci_acpi_proc_id;
  struct context *scheduler;
  struct taskstate ts;
  struct segdesc gdt[NSEGS];
  volatile uint started;
  int spinlock_count;
  int dbloaded;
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
  uint64_t r15;
  uint64_t r14;
  uint64_t r13;
  uint64_t r12;
  uint64_t rdi;
  uint64_t rsi;
  uint64_t rbx;
  uint64_t rbp;
  uint64_t rip;
};

#endif
