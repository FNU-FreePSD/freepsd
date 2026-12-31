#pragma once
#include "kern/defs.h"
#include "kern/proc.h"
#include "kern/memlayout.h"
#include "kern/mmu.h"
#define UACCESS_DIRECT 1

static int may_fault(void) {
  int ok;

  spinlock_enter();
  ok = curcpu()->spinlock_count == 1;
  spinlock_exit();
  return ok;
}

int copy_user(void *dst, const void *src, size_t len, uintptr_t *onfault);
int copy_user_str(char *dst, const char *src, size_t len, size_t *done,
                  uintptr_t *onfault);

static int own_space(pte_t *pgdir, uintptr_t va, size_t len) {
  return curproc != 0 && pgdir == curproc->p_p->pgdir && va < USERTOP &&
         len <= USERTOP - va;
}
