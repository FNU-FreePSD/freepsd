#pragma once
#include "inc/types.h"
#include <machine/x86.h>
extern unsigned long timebase;
#define TIMEBASE timebase
static inline int cpu_intr_enabled(void) {
  ulong s;
  __asm__ volatile("csrr %0, sstatus" : "=r"(s) :: "memory");
  return !!(s & 2);
}
static inline int cpu_intr_disable(void) {
  ulong s;
  __asm__ volatile("csrrci %0, sstatus, 2" : "=r"(s) :: "memory");
  return !!(s & 2);
}
static inline void cpu_intr_enable(void) { __asm__ volatile("csrsi sstatus, 2" ::: "memory"); }
static inline void cpu_relax(void) { __asm__ volatile("nop"); }
static inline void cpu_barrier(void) { __asm__ volatile("fence rw,rw" ::: "memory"); }
static inline uint64_t cpu_counter(void) {
  ulong t;
  __asm__ volatile("rdtime %0" : "=r"(t));
  return t;
}
static inline uint64_t cpu_counter_hz(void) { return TIMEBASE; }
static inline void cpu_intr_window(void) { cpu_intr_enable(); cpu_relax(); cpu_intr_disable(); }
static inline void cpu_cache_flush(void) { __asm__ volatile("fence.i" ::: "memory"); }
static inline void cpu_halt(void) { __asm__ volatile("wfi"); }
void cpu_park_halt(void);
