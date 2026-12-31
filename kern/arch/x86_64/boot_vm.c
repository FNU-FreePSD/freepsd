#include "boot_vm.h"
#include "defs.h"
#include "memlayout.h"
#include "mmu.h"
#include "x86.h"

#define GB (1ULL << 30)
#define MB2 (1ULL << 21)

void hat_boot_tables(uint64_t lo, uint64_t hi, boot_table_fn visit) {
  uint64_t l4 = PTE_ADDR(rcr3()), l3, l2, *p4, *p3, *p2;
  int i, j, k;

  visit(l4, lo, hi);
  p4 = (uint64_t *)P2V(l4);
  for (i = 0; i < 512; i++) {
    if (!(p4[i] & PTE_P))
      continue;
    visit(l3 = PTE_ADDR(p4[i]), lo, hi);
    p3 = (uint64_t *)P2V(l3);
    for (j = 0; j < 512; j++) {
      if (!(p3[j] & PTE_P) || (p3[j] & PTE_PS))
        continue;
      visit(l2 = PTE_ADDR(p3[j]), lo, hi);
      p2 = (uint64_t *)P2V(l2);
      for (k = 0; k < 512; k++)
        if ((p2[k] & PTE_P) && !(p2[k] & PTE_PS))
          visit(PTE_ADDR(p2[k]), lo, hi);
    }
  }
}

uint64_t hat_resume_pages(uint64_t pages) {
  return 4 + (pages + GB / PGSIZE - 1) / (GB / PGSIZE);
}

uchar *hat_resume_addr(uint64_t pa) {
  return (uchar *)(pa < GB ? KERNBASE + pa : pa);
}

uint64_t hat_resume_setup(uint64_t base, uint64_t pages) {
  uchar *pt = P2V(base);
  uint64_t *pml4 = (uint64_t *)pt, *lo = (uint64_t *)(pt + PGSIZE),
           *hi = (uint64_t *)(pt + 2 * PGSIZE), *pdk = (uint64_t *)(pt + 3 * PGSIZE);
  uint64_t gbs = hat_resume_pages(pages) - 4, g, i;

  memset(pt, 0, (4 + gbs) * PGSIZE);
  pml4[0] = (base + PGSIZE) | PTE_P | PTE_W;
  pml4[511] = (base + 2 * PGSIZE) | PTE_P | PTE_W;
  hi[510] = (base + 3 * PGSIZE) | PTE_P | PTE_W;
  for (i = 0; i < 512; i++)
    pdk[i] = (i * MB2) | PTE_P | PTE_W | PTE_PS;
  for (g = 0; g < gbs; g++) {
    uint64_t *pd = (uint64_t *)(pt + (4 + g) * PGSIZE);

    lo[g] = (base + (4 + g) * PGSIZE) | PTE_P | PTE_W;
    for (i = 0; i < 512; i++)
      pd[i] = (g * GB + i * MB2) | PTE_P | PTE_W | PTE_PS;
  }
  return base;
}
