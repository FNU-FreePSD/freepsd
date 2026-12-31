#include "vio.h"

// Modern MMIO only. Negotiate VERSION_1 and the requested low feature bits.
int vio_open_next(struct vio *v, uint device, uint features, uint first) {
  for (uint i = first; i < board.slots; i++) {
    v->regs = (volatile uint *)(VIRTIO_VA + i * PGSIZE);
    if (vio_read(v, 0) != 0x74726976 || vio_read(v, 8) != device ||
        vio_read(v, 4) != 2)
      continue;
    v->irq = board.virtio[i].irq;
    vio_write(v, 0x70, 0);
    ulong start = cpu_counter();
    while (vio_read(v, 0x70))
      if (cpu_counter() - start > timebase)
        return -1;
    vio_write(v, 0x70, 1);
    vio_write(v, 0x70, 3);
    for (uint bank = 0; bank < 2; bank++) {
      uint bits = bank ? 1 : features;
      vio_write(v, 0x14, bank);
      if ((vio_read(v, 0x10) & bits) != bits)
        return -1;
      vio_write(v, 0x24, bank);
      vio_write(v, 0x20, bits);
    }
    vio_write(v, 0x70, 11);
    return (vio_read(v, 0x70) & 8) ? 0 : -1;
  }
  return -1;
}

int vio_queue(struct vio *v, uint index, struct vqueue *q) {
  vio_write(v, 0x30, index);
  if (vio_read(v, 0x44) || vio_read(v, 0x34) < VQ_N)
    return -1;
  vio_write(v, 0x38, VQ_N);
  uintptr_t addr[] = {V2P(q->desc), V2P(&q->avail), V2P(&q->used)};
  for (int i = 0; i < 3; i++) {
    vio_write(v, 0x80 + 16 * i, addr[i]);
    vio_write(v, 0x84 + 16 * i, addr[i] >> 32);
  }
  vio_write(v, 0x44, 1);
  return 0;
}

int vio_open(struct vio *v, uint device, uint features) {
  return vio_open_next(v, device, features, 0);
}
