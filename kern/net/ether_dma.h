#ifndef PRONINX_ETHER_DMA_H
#define PRONINX_ETHER_DMA_H

#include "defs.h"
#include "memlayout.h"
#include "mmu.h"

/* A page of 16-byte descriptors and a standard MTU buffer per slot.
 * Page allocations are physically contiguous and coherent on amd64. */
#define ETH_DMA_SIZE 2048
#define ETH_DMA_COUNT (PGSIZE / 16)
struct ether_dma {
  void *desc;
  char *buf[ETH_DMA_COUNT];
};

static inline void ether_dma_free(struct ether_dma *ring) {
  for (uint i = 0; i < ETH_DMA_COUNT; i += PGSIZE / ETH_DMA_SIZE)
    if (ring->buf[i]) page_free(ring->buf[i]);
  if (ring->desc) page_free(ring->desc);
  memset(ring, 0, sizeof(*ring));
}

static inline int ether_dma_alloc(struct ether_dma *ring) {
  if (!(ring->desc = page_alloc())) return -1;
  memset(ring->desc, 0, PGSIZE);
  for (uint i = 0; i < ETH_DMA_COUNT; i += PGSIZE / ETH_DMA_SIZE) {
    char *p = page_alloc();
    if (!p) {
      ether_dma_free(ring);
      return -1;
    }
    for (uint j = 0; j < PGSIZE / ETH_DMA_SIZE; j++)
      ring->buf[i + j] = p + j * ETH_DMA_SIZE;
  }
  return 0;
}
#endif
