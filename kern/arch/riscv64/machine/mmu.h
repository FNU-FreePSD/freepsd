#pragma once
#include "inc/types.h"
#include <abi/param.h>
#define PGSHIFT FNU_PAGE_SHIFT
#define PGSIZE (1 << PGSHIFT)
#define PGROUNDDOWN(a) ((a) & ~(uintptr_t)(PGSIZE - 1))
#define PGROUNDUP(a) (((a) + PGSIZE - 1) & ~(uintptr_t)(PGSIZE - 1))
struct trapframe {
  uint64_t x[32], pc, status;
};
typedef struct trapframe trapframe_t;
