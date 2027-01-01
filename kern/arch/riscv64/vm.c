#include "board.h"
#include "defs.h"
#include "memlayout.h"
#include "boot_vm.h"
#include "uvm.h"
#include <machine/pte.h>

static pte_t ecam[512] __aligned(PGSIZE);
static pte_t root[512] __aligned(PGSIZE);
static pte_t ram[512] __aligned(PGSIZE);
static pte_t heap[512] __aligned(PGSIZE);
static pte_t io[512] __aligned(PGSIZE), devices[512] __aligned(PGSIZE);
pte_t *kernel_pgdir = root;
extern char text_end[], data_start[];

void hat_switch(pte_t *pgdir) {
  ulong satp = (8UL << 60) | ((uintptr_t)pgdir >> PGSHIFT);
  __asm__ volatile("sfence.vma; csrw satp, %0; sfence.vma; fence.i" :: "r"(satp) : "memory");
}

void hat_kern_setup(void) {
  if (board.ecam_size && board.pci_size) {
    root[PCI_ALIAS >> 30] = rv_pte(ecam, 0);
    for (ulong off = 0; off < board.ecam_size; off += 2UL << 20)
      ecam[off >> 21] = rv_pte((void *)(board.ecam + off), R | W | A | D);
    root[(PCI_ALIAS + board.pci_mem) >> 30] =
        rv_pte((void *)board.pci_mem, R | W | A | D);
  }
  root[VIRTIO_VA >> 30] = rv_pte(io, 0);
  io[(VIRTIO_VA >> 21) & 511] = rv_pte(devices, 0);
  for (uint i = 0; i < board.slots; i++)
    devices[((VIRTIO_VA >> PGSHIFT) & 511) + i] =
        rv_pte((void *)(board.virtio[i].base), R | W | A | D);
  // The PLIC priority, enable and context registers occupy two superpages.
  for (uint offset = 0; offset < (4UL << 20); offset += 1U << 21)
    io[((PLIC_VA + offset) >> 21) & 511] =
        rv_pte((void *)(board.plic + offset), R | W | A | D);
  root[RAM_BASE >> 30] = rv_pte(ram, 0);
  root[KHEAP_BASE >> 30] = rv_pte(heap, 0);
  // OpenSBI retains the first superpage. Kernel sections start on 2 MiB boundaries.
  for (uintptr_t pa = RAM_BASE + (1UL << 21); pa < RAM_END; pa += 1UL << 21) {
    int flags = pa < (uintptr_t)text_end ? X : pa >= (uintptr_t)data_start ? W : 0;
    ram[(pa >> 21) & 511] = rv_pte((void *)pa, R | flags | A | D);
  }
  hat_switch(root);
}

void hat_boot_tables(uint64_t lo, uint64_t hi, boot_table_fn visit) {
  // OpenSBI enters with paging off.
  (void)lo; (void)hi; (void)visit;
}

static pte_t *table(int alloc) {
  char *mem = alloc == WALK_NOSLEEP ? page_alloc_optional() : page_alloc();
  if (mem)
    memset(mem, 0, PGSIZE);
  return (pte_t *)mem;
}

pte_t *hat_alloc(void) {
  pte_t *p = table(1);
  if (p)
    memcpy(p, root, PGSIZE);
  return p;
}

static pte_t *walk(pte_t *p, uintptr_t va, int alloc) {
  for (int shift = 30; shift >= 21; shift -= 9) {
    pte_t *slot = &p[(va >> shift) & 511];
    if (!*slot) {
      if (!alloc || !(p = table(alloc)))
        return 0;
      *slot = rv_pte(p, 0);
    } else {
      if (*slot & (R | W | X))
        return 0;
      p = (pte_t *)pte_page(*slot);
    }
  }
  return &p[(va >> PGSHIFT) & 511];
}

pte_t *hat_pte(pte_t *p, const void *va, int alloc) {
  return (uintptr_t)va < USERTOP ? walk(p, (uintptr_t)va, alloc) : 0;
}

int hat_memload(pte_t *p, uintptr_t va, char *mem, int prot) {
  pte_t *slot = hat_pte(p, (void *)va, 1);
  if (!slot || *slot)
    return -1;
  *slot = pte_map(mem, prot, 0, prot & FNU_MEM_WRITE);
  return 0;
}

static void discard(pte_t p) {
  if (pte_swapped(p))
    swap_free_slot(p);
  else if (pte_present(p) && !pte_cached(p))
    page_free(pte_page(p));
}

void hat_free(pte_t *p) {
  if (!p || p == root)
    panic("invalid user page table");
  if (p[0]) {
    pte_t *mid = (pte_t *)pte_page(p[0]);
    for (int i = 0; i < 512; i++) {
      if (!mid[i])
        continue;
      pte_t *leaf = (pte_t *)pte_page(mid[i]);
      for (int j = 0; j < 512; j++)
        discard(leaf[j]);
      page_free((char *)leaf);
    }
    page_free((char *)mid);
  }
  page_free((char *)p);
}

uint64_t hat_resident(pte_t *p) {
  uint64_t count = 0;
  if (p[0]) {
    pte_t *mid = (pte_t *)pte_page(p[0]);
    for (int i = 0; i < 512; i++)
      if (mid[i]) {
        pte_t *leaf = (pte_t *)pte_page(mid[i]);
        for (int j = 0; j < 512; j++)
          count += pte_present(leaf[j]);
      }
  }
  return count;
}

int hat_range_empty(pte_t *p, uintptr_t va, size_t len) {
  for (uintptr_t a = PGROUNDDOWN(va); a < va + len; a += PGSIZE) {
    pte_t *slot = hat_pte(p, (void *)a, 0);
    if (slot && *slot)
      return 0;
  }
  return 1;
}

int hat_kmap(uintptr_t va, char *page) {
  pte_t *slot = walk(root, va, WALK_NOSLEEP);
  if (!slot || *slot)
    return -1;
  *slot = rv_pte(page, R | W | A | D);
  return 0;
}
char *hat_kunmap(uintptr_t va) {
  pte_t *slot = walk(root, va, 0);
  if (!slot || !*slot)
    return 0;
  char *mem = pte_page(*slot);
  *slot = 0;
  return mem;
}
/* Device MMIO is mapped in the direct map for the addresses we use. */
void *ioremap(uint64_t pa, uint64_t size) {
  if (size && pa >= board.pci_mem && size <= board.pci_size &&
      pa - board.pci_mem <= board.pci_size - size)
    return (void *)(PCI_ALIAS + pa);
  return 0;
}
void *ioremap_wc(uint64_t pa, uint64_t size) { return ioremap(pa, size); }
void tlb_flush_local(void) { __asm__ volatile("sfence.vma; fence.i" ::: "memory"); }
void tlb_shootdown(void) { tlb_flush_local(); rv_remote_flush(); }
void kmap_update(void) { tlb_shootdown(); }

uint64_t hat_unload(pte_t *p, uintptr_t va, size_t len) {
  uint64_t count = 0;
  for (uintptr_t a = PGROUNDDOWN(va); a < va + len; a += PGSIZE) {
    pte_t *slot = hat_pte(p, (void *)a, 0);
    if (!slot)
      continue;
    count += pte_present(*slot);
    discard(*slot);
    *slot = 0;
  }
  return count;
}
