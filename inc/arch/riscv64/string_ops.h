#pragma once
#include "inc/types.h"

#define BULK_MIN 256
typedef uint64_t rv_word __aligned(1);
static inline void bulk_copy(char *dst, const char *src, size_t words) {
  for (size_t i = 0; i < words; i++)
    ((rv_word *)dst)[i] = ((const rv_word *)src)[i];
}
static inline void bulk_fill(char *dst, uint64_t value, size_t words) {
  for (size_t i = 0; i < words; i++)
    ((rv_word *)dst)[i] = value;
}
