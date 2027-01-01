#pragma once
#include "inc/types.h"

#define RV_HARTS 16
#define RV_SLOTS 16

struct rv_board {
  unsigned long hart[RV_HARTS];
  unsigned count, slots, context;
  uintptr_t plic, imsic;
  uintptr_t ecam, ecam_size, pci_mem, pci_size;
  unsigned pci_irq[4][4];
  struct {
    uintptr_t base;
    unsigned irq;
  } virtio[RV_SLOTS];
};
extern struct rv_board board;
extern uintptr_t ram_end;
extern unsigned long timebase;
int rv_fdt(const void *, size_t, unsigned long);
void rv_start_harts(void);
void rv_remote_flush(void);
