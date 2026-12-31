#pragma once
#include "board.h"
#include "memlayout.h"
#include "mmu.h"
#include <machine/cpu.h>

#define VQ_N 32
enum { VQ_NEXT = 1, VQ_WRITE = 2 };
struct vio {
  volatile uint *regs;
  uint irq;
};
struct vdesc {
  uint64_t addr;
  uint len;
  ushort flags, next;
};
struct vqueue {
  struct vdesc desc[VQ_N] __aligned(16);
  struct { ushort flags, idx, ring[VQ_N]; } avail;
  volatile struct {
    ushort flags, idx;
    struct { uint id, len; } ring[VQ_N];
  } used;
  ushort consumed;
};

static inline void vio_fence(void) {
  __asm__ volatile("fence iorw, iorw" ::: "memory");
}
static inline uint vio_read(struct vio *v, uint off) {
  uint x = v->regs[off / 4];
  vio_fence();
  return x;
}
static inline void vio_write(struct vio *v, uint off, uint x) {
  vio_fence();
  v->regs[off / 4] = x;
  vio_fence();
}
static inline void vio_submit(struct vqueue *q, ushort id) {
  q->avail.ring[q->avail.idx % VQ_N] = id;
  vio_fence();
  q->avail.idx++;
}
int vio_open(struct vio *, uint, uint);
int vio_queue(struct vio *, uint, struct vqueue *);
int vio_open_next(struct vio *, uint, uint, uint);
