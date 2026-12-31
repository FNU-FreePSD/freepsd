#ifndef FREEPSD_STRING_OPS_H
#define FREEPSD_STRING_OPS_H

#include "inc/types.h"

#define BULK_MIN 256

/* The ABI keeps the direction flag clear. Counts are in 64-bit words. */
static inline void bulk_copy(char *d, const char *s, size_t words) {
  __asm __volatile("rep movsq" : "+D"(d), "+S"(s), "+c"(words) : : "memory");
}

static inline void bulk_fill(char *d, uint64_t value, size_t words) {
  __asm __volatile("rep stosq" : "+D"(d), "+c"(words) : "a"(value) : "memory");
}

#endif
