#include "defs.h"
#include "proc.h"
#include "context.h"
#include "memlayout.h"
#include "board.h"
#include "rv.h"
#include <machine/cpu.h>

extern void rv_secondary(void);
static struct {
  uintptr_t sp;
  struct cpu_info *cpu;
} bootstrap[RV_HARTS];
static char stacks[RV_HARTS - 1][KSTACKSIZE] __aligned(16);
static ulong online;
static int released;

struct cpu_info *curcpu(void) {
  struct cpu_info *cpu;
  __asm__ volatile("mv %0, tp" : "=r"(cpu));
  return cpu;
}

static long sbi_call(ulong ext, ulong fn, ulong arg, ulong base, ulong start, ulong size) {
  register ulong a0 __asm__("a0") = arg;
  register ulong a1 __asm__("a1") = base;
  register ulong a2 __asm__("a2") = start;
  register ulong a3 __asm__("a3") = size;
  register ulong a6 __asm__("a6") = fn;
  register ulong a7 __asm__("a7") = ext;
  __asm__ volatile("ecall" : "+r"(a0), "+r"(a1) :
                   "r"(a2), "r"(a3), "r"(a6), "r"(a7) : "memory");
  return !a0 && ext == 0x48534d && fn == 2 ? (long)a1 : (long)a0;
}

void cpu_notify(struct cpu_info *c) {
  ulong bit = 1UL << board.hart[c - cpus];
  if ((__atomic_load_n(&online, __ATOMIC_ACQUIRE) & bit) &&
      sbi_call(0x735049, 0, bit, 0, 0, 0))
    panic("SBI send IPI failed");
}

void rv_remote_flush(void) {
  ulong mask = __atomic_load_n(&online, __ATOMIC_ACQUIRE);
  if (!(mask & (mask - 1)))
    return;
  mask &= ~(1UL << board.hart[curcpu() - cpus]);
  if (sbi_call(0x52464e43, 1, mask, 0, 0, ~0UL) ||
      sbi_call(0x52464e43, 0, mask, 0, 0, 0))
    panic("SBI remote fence failed");
}

void rv_secondary_main(void) {
  __asm__ volatile("csrw stvec, %0" :: "r"(rv_trap));
  hat_switch(kernel_pgdir);
  struct cpu_info *c = curcpu();
  c->pcputicks = ticks;
  __atomic_fetch_or(&online, 1UL << board.hart[c - cpus], __ATOMIC_RELEASE);
  __atomic_store_n(&c->started, 1, __ATOMIC_RELEASE);
  // Wait until the boot CPU has finished bringing up the system.
  while (!__atomic_load_n(&released, __ATOMIC_ACQUIRE))
    cpu_relax();
  __asm__ volatile("csrs sie, %0" :: "r"(34UL));
  timer_arm();
  scheduler();
}

void rv_start_harts(void) {
  __atomic_store_n(&released, 0, __ATOMIC_RELEASE);
  online = 1UL << board.hart[0];
  for (int i = 1; i < ncpus; i++) {
    cpus[i].park = cpus[i].parked = 0;
    bootstrap[i].sp = (uintptr_t)stacks[i - 1] + KSTACKSIZE;
    bootstrap[i].cpu = &cpus[i];
    cpu_barrier();
    long err = sbi_call(0x48534d, 0, board.hart[i], V2P(rv_secondary), V2P(&bootstrap[i]), 0);
    if (err)
      panic("SBI hart_start %lu: %ld", board.hart[i], err);
    ulong start = cpu_counter();
    while (!__atomic_load_n(&cpus[i].started, __ATOMIC_ACQUIRE))
      if (cpu_counter() - start > timebase)
        panic("hart %lu startup timeout", board.hart[i]);
    printf("SMP: hart %lu online as cpu%d\n", board.hart[i], i);
  }
}

void rv_release_harts(void) {
  __atomic_store_n(&released, 1, __ATOMIC_RELEASE);
}

// A parked hart must leave its kernel stack before the image can overwrite it.
void cpu_park_halt(void) {
  cpu_intr_disable();
  __atomic_fetch_and(&online, ~(1UL << board.hart[curcpu() - cpus]), __ATOMIC_RELEASE);
  sbi_call(0x48534d, 1, 0, 0, 0, 0);
  panic("SBI hart_stop returned");
}

void rv_wait_parked(void) {
  for (int i = 1; i < ncpus; i++) {
    ulong start = cpu_counter();
    while (sbi_call(0x48534d, 2, board.hart[i], 0, 0, 0) != 1) {
      if (cpu_counter() - start > timebase)
        panic("hart %lu did not stop", board.hart[i]);
      cpu_relax();
    }
  }
}
