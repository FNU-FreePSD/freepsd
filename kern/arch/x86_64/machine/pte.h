#ifndef FREEPSD_MACHINE_PTE_H
#define FREEPSD_MACHINE_PTE_H

#include "inc/abi.h"
#include "memlayout.h"
#include "mmu.h"

pte_t vm_nx(void);

static inline int pte_present(pte_t p) { return (p & PTE_P) != 0; }
static inline int pte_cached(pte_t p) { return (p & PTE_CACHE) != 0; }
static inline int pte_swapped(pte_t p) { return (p & PTE_SWAPPED) != 0; }
static inline int pte_user(pte_t p) { return (p & PTE_U) != 0; }
static inline int pte_writable(pte_t p) { return (p & PTE_W) != 0; }
static inline int pte_dirty(pte_t p) { return (p & PTE_D) != 0; }
static inline int pte_accessed(pte_t p) { return (p & PTE_A) != 0; }
static inline void pte_clear_dirty(pte_t *p) { *p &= ~(pte_t)PTE_D; }
static inline void pte_clear_accessed(pte_t *p) { *p &= ~(pte_t)PTE_A; }
static inline void pte_allow_write(pte_t *p) { *p |= PTE_W; }
static inline void pte_deny_write(pte_t *p) { *p &= ~(pte_t)PTE_W; }
static inline char *pte_page(pte_t p) { return P2V(PTE_ADDR(p)); }
static inline uint64_t pte_slot(pte_t p) { return PTE_SLOT(p); }

static inline pte_t pte_map(char *page, int prot, int cached, int writable) {
  return V2P(page) | PTE_P | (prot ? PTE_U : 0) | (cached ? PTE_CACHE : 0) |
         (writable ? PTE_W : 0) | ((prot & FNU_MEM_EXEC) ? 0 : vm_nx());
}

/* Write permission is restored lazily by the fault handler. */
static inline void pte_protect(pte_t *p, int prot) {
  if (!(prot & FNU_MEM_WRITE))
    pte_deny_write(p);
  if (prot & FNU_MEM_EXEC)
    *p &= ~PTE_NX;
  else
    *p |= vm_nx();
  if (prot & (FNU_MEM_READ | FNU_MEM_WRITE | FNU_MEM_EXEC))
    *p |= PTE_U;
  else
    *p &= ~(pte_t)PTE_U;
}

static inline pte_t pte_swap_out(pte_t p, uint64_t slot) {
  return SLOT_PTE(slot) | PTE_SWAPPED | (p & (PTE_U | PTE_W | PTE_NX));
}

static inline pte_t pte_swap_in(pte_t p, char *page) {
  return V2P(page) | PTE_P | (p & (PTE_U | PTE_W | PTE_NX));
}

static inline pte_t pte_copy_page(pte_t p, char *page) {
  return V2P(page) | PTE_FLAGS(p) | (p & PTE_NX);
}

#endif
