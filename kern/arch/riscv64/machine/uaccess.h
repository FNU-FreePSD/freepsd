#pragma once
#include "proc.h"
#include "defs.h"
#include "memlayout.h"
#include "mmu.h"
#include "uvm.h"
#define UACCESS_DIRECT 0
static inline int may_fault(void) { return curcpu()->spinlock_count == 0; }
