#pragma once
#include "inc/abi.h"
#include <machine/mmu.h>

// RSW bits distinguish object cache pages and nonresident swap slots.
enum { V=1, R=2, W=4, X=8, U=16, A=64, D=128, CACHE=256, SWAP=512 };
static inline int pte_present(pte_t p) { return (p & V) != 0; }
static inline int pte_user(pte_t p) { return (p & U) != 0; }
static inline int pte_writable(pte_t p) { return (p & W) != 0; }
static inline int pte_cached(pte_t p) { return (p & CACHE) != 0; }
static inline int pte_swapped(pte_t p) { return (p & SWAP) != 0; }
static inline int pte_dirty(pte_t p) { return (p & D) != 0; }
static inline int pte_accessed(pte_t p) { return (p & A) != 0; }
static inline void pte_clear_dirty(pte_t *p) { *p &= ~D; }
static inline void pte_clear_accessed(pte_t *p) { *p &= ~A; }
static inline void pte_allow_write(pte_t *p) { *p |= W; }
static inline void pte_deny_write(pte_t *p) { *p &= ~W; }
static inline char *pte_page(pte_t p) { return (char *)(p >> 10 << PGSHIFT); }
static inline uint64_t pte_slot(pte_t p) { return p >> 10; }
static inline pte_t rv_pte(const void *pa, int flags) {
  return ((uintptr_t)pa >> PGSHIFT << 10) | V | flags;
}
static inline pte_t pte_map(char *page, int prot, int cached, int writable) {
  return rv_pte(page, R | (prot ? U : 0) | (cached ? CACHE : 0) |
                (writable ? W : 0) | ((prot & FNU_MEM_EXEC) ? X : 0));
}
static inline void pte_protect(pte_t *p, int prot) {
  if (!(prot & FNU_MEM_WRITE))
    pte_deny_write(p);
  *p = (*p & ~(U | X)) | (prot ? U : 0) | ((prot & FNU_MEM_EXEC) ? X : 0);
}
static inline pte_t pte_swap_out(pte_t p, uint64_t slot) {
  return (slot << 10) | SWAP | (p & (U | W | X));
}
static inline pte_t pte_swap_in(pte_t p, char *page) {
  return rv_pte(page, R | (p & (U | W | X)));
}
static inline pte_t pte_copy_page(pte_t p, char *page) {
  return rv_pte(page, p & 1023);
}
