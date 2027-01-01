#ifndef FREEPSD_MACHINE_CPU_H
#define FREEPSD_MACHINE_CPU_H

#include "mmu.h"
#include "x86.h"

uint64_t delay_tsc_hz(void);

static inline int cpu_intr_enabled(void) { return readeflags() & FL_IF; }

/* Return the previous local interrupt state, nonzero if enabled. */
static inline int cpu_intr_disable(void) {
  int enabled = cpu_intr_enabled();
  cli();
  return enabled;
}

static inline void cpu_intr_enable(void) { sti(); }
static inline void cpu_relax(void) { __asm __volatile("pause"); }
static inline void cpu_barrier(void) { mb(); }

/* A zero frequency means the counter is not calibrated yet. */
static inline uint64_t cpu_counter_hz(void) { return delay_tsc_hz(); }
static inline uint64_t cpu_counter(void) { return rdtsc(); }

static inline void cpu_intr_window(void) { __asm __volatile("sti; pause; cli"); }
static inline void cpu_cache_flush(void) { wbinvd(); }
static inline void cpu_halt(void) { __asm __volatile("cli; hlt"); }

static inline void cpu_park_halt(void) { cpu_halt(); }
#endif
