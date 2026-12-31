#ifndef FREEPSD_MACHINE_ENTROPY_H
#define FREEPSD_MACHINE_ENTROPY_H

#include <machine/x86.h>

static int have_rdseed(void) {
  uint32_t a, b, c, d;

  cpuid_count(0, 0, &a, &b, &c, &d);
  if (a < 7)
    return 0;
  cpuid_count(7, 0, &a, &b, &c, &d);
  return (b & (1u << 18)) != 0;
}

static int have_rdrand(void) {
  uint32_t a, b, c, d;

  cpuid_count(1, 0, &a, &b, &c, &d);
  return (c & (1u << 30)) != 0;
}

static int cpu_random(uint64_t *out, int seed) {
  unsigned char ok = 0;
  uint64_t value = 0;
  int i;

  for (i = 0; i < 10; i++) {
    if (seed)
      __asm __volatile("rdseed %0; setc %1" : "=r"(value), "=qm"(ok));
    else
      __asm __volatile("rdrand %0; setc %1" : "=r"(value), "=qm"(ok));
    if (ok) {
      *out = value;
      return 0;
    }
  }
  return -1;
}

static inline unsigned cpu_entropy_sources(void) {
  return have_rdseed() | (have_rdrand() << 1);
}

static inline int cpu_entropy_word(unsigned sources, uint64_t *word) {
  return ((sources & 1) && cpu_random(word, 1) == 0) ||
         ((sources & 2) && cpu_random(word, 0) == 0);
}

#endif
