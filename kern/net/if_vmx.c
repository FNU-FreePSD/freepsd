/*	$OpenBSD: if_vmx.c,v 1.97 2026/12/07 20:13:43 jan Exp $	*/

/*
 * Copyright (c) 2013 Tsubai Masanari
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */


/* OpenProninx port. Revision 1, one queue pair, one interrupt vector.
 * DMA pages replace bus_dmamap and the ifnet interface copies frames. */
#include "defs.h"
#include "driver.h"
#include "malloc.h"
#include "mutex.h"
#include "if.h"
#include "ether_dma.h"
#include "if_vmxreg.h"

#define htole32(x) ((uint32_t)(x))
#define VMXNET3_DRIVER_VERSION 0x00010000

#define VMX_TX_GEN	htole32(VMXNET3_TX_GEN_M << VMXNET3_TX_GEN_S)
#define VMX_TXC_GEN	htole32(VMXNET3_TXC_GEN_M << VMXNET3_TXC_GEN_S)
#define VMX_RX_GEN	htole32(VMXNET3_RX_GEN_M << VMXNET3_RX_GEN_S)
#define VMX_RXC_GEN	htole32(VMXNET3_RXC_GEN_M << VMXNET3_RXC_GEN_S)

struct vmxnet3_softc {
  struct ifnet ifp;
  struct mutex lock;
  volatile uint32_t *bar0, *bar1;
  struct vmxnet3_driver_shared *sc_ds;
  struct vmxnet3_txq_shared *ts;
  struct vmxnet3_rxq_shared *rs;
  struct ether_dma tx, rx[2];
  volatile struct vmxnet3_txcompdesc *txcd;
  volatile struct vmxnet3_rxcompdesc *rxcd;
  uint txprod, txcons, txnext, rxnext;
  uint txgen, tcgen, rcgen;
  int running;
};

_Static_assert(sizeof(struct vmxnet3_txq_shared) == 256, "TX shared ABI");
_Static_assert(sizeof(struct vmxnet3_rxq_shared) == 256, "RX shared ABI");
_Static_assert(sizeof(struct vmxnet3_driver_shared) <= PGSIZE, "driver ABI");
_Static_assert(sizeof(struct vmxnet3_rxdesc) == 16 && sizeof(struct vmxnet3_txdesc) == 16,
               "VMXNET3 descriptors");

#define READ_BAR1(sc, reg) ((sc)->bar1[(reg) / 4])
#define WRITE_BAR0(sc, reg, val) ((sc)->bar0[(reg) / 4] = (val))
#define WRITE_BAR1(sc, reg, val) ((sc)->bar1[(reg) / 4] = (val))
#define WRITE_CMD(sc, cmd) WRITE_BAR1(sc, VMXNET3_BAR1_CMD, cmd)

static void vmxnet3_link_state(struct vmxnet3_softc *sc) {
  WRITE_CMD(sc, VMXNET3_CMD_GET_LINK);
  uint x = READ_BAR1(sc, VMXNET3_BAR1_CMD);
  int state = (x & 1) ? LINK_STATE_UP : LINK_STATE_DOWN;
  if_link_state_change(&sc->ifp, state, (x & 1) ? (x >> 16) * 1000000ULL : 0);
}

static inline void
vmxnet3_enable_intr(struct vmxnet3_softc *sc, int irq)
{
	WRITE_BAR0(sc, VMXNET3_BAR0_IMASK(irq), 0);
}

static inline void
vmxnet3_disable_intr(struct vmxnet3_softc *sc, int irq)
{
	WRITE_BAR0(sc, VMXNET3_BAR0_IMASK(irq), 1);
}


static void vmxnet3_txintr(struct vmxnet3_softc *sc) {
  while (sc->txcons != sc->txprod) {
    volatile struct vmxnet3_txcompdesc *txcd = &sc->txcd[sc->txnext];
    if ((txcd->txc_word3 & VMX_TXC_GEN) != sc->tcgen) break;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    uint idx = txcd->txc_word0 & VMXNET3_TXC_EOPIDX_M;
    if (idx >= ETH_DMA_COUNT) break;
    sc->txcons = (idx + 1) % ETH_DMA_COUNT;
    if (++sc->txnext == ETH_DMA_COUNT) {
      sc->txnext = 0;
      sc->tcgen ^= VMX_TXC_GEN;
    }
  }
}

static int vmxnet3_start(struct ifnet *ifp, const void *frame, uint len) {
  struct vmxnet3_softc *sc = ifp->if_softc;
  if (len > ETHER_MAX_LEN) return -1;
  mtx_enter(&sc->lock);
  uint prod = sc->txprod;
  vmxnet3_txintr(sc);
  if (!sc->running || (prod + 1) % ETH_DMA_COUNT == sc->txcons) {
    mtx_leave(&sc->lock);
    return -1;
  }
  volatile struct vmxnet3_txdesc *txd = sc->tx.desc;
  memmove(sc->tx.buf[prod], frame, len);
  txd[prod].tx_addr = V2P(sc->tx.buf[prod]);
  txd[prod].tx_word3 = VMXNET3_TX_EOP | VMXNET3_TX_COMPREQ;
  __atomic_thread_fence(__ATOMIC_RELEASE);
  txd[prod].tx_word2 = len | sc->txgen;
  if (++prod == ETH_DMA_COUNT) {
    prod = 0;
    sc->txgen ^= VMX_TX_GEN;
  }
  sc->txprod = prod;
  WRITE_BAR0(sc, VMXNET3_BAR0_TXH(0), prod);
  mtx_leave(&sc->lock);
  return 0;
}

static void vmxnet3_rxintr(struct vmxnet3_softc *sc) {
  uint next = sc->rxnext, rgen = sc->rcgen;
  for (uint n = 0; n < ETH_DMA_COUNT; n++) {
    volatile struct vmxnet3_rxcompdesc *rxcd = &sc->rxcd[next];
    if ((rxcd->rxc_word3 & VMX_RXC_GEN) != rgen) break;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (++next == ETH_DMA_COUNT) {
      next = 0;
      rgen ^= VMX_RXC_GEN;
    }
    uint flags = rxcd->rxc_word0, status = rxcd->rxc_word2;
    uint idx = (flags >> VMXNET3_RXC_IDX_S) & VMXNET3_RXC_IDX_M;
    uint rid = (flags >> VMXNET3_RXC_QID_S) & VMXNET3_RXC_QID_M;
    if (rid > 1 || idx >= ETH_DMA_COUNT) {
      __atomic_fetch_add(&sc->ifp.if_iqdrops, 1, __ATOMIC_RELAXED);
      continue;
    }
    uint len = status & VMXNET3_RXC_LEN_M;
    if (!rid && (flags & VMXNET3_RXC_SOP) && (flags & VMXNET3_RXC_EOP) &&
        !(status & VMXNET3_RXC_ERROR) && len <= ETHER_MAX_LEN)
      if_input(&sc->ifp, sc->rx[rid].buf[idx], len);
    else
      __atomic_fetch_add(&sc->ifp.if_iqdrops, 1, __ATOMIC_RELAXED);
    volatile struct vmxnet3_rxdesc *ring = sc->rx[rid].desc;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    ring[idx].rx_word2 ^= VMX_RX_GEN;
    if (sc->rs->update_rxhead)
      WRITE_BAR0(sc, rid ? VMXNET3_BAR0_RXH2(0) : VMXNET3_BAR0_RXH1(0),
                 (idx + 1) % ETH_DMA_COUNT);
  }
  sc->rxnext = next;
  sc->rcgen = rgen;
}

static int vmxnet3_intr(struct device *dev) {
  struct vmxnet3_softc *sc = dev->driver_data;
  if (!sc) return 0;
  mtx_enter(&sc->lock);
  if (!sc->running || (dev->intr.kind == PCI_INTR_INTX &&
                       READ_BAR1(sc, VMXNET3_BAR1_INTR) == 0)) {
    mtx_leave(&sc->lock);
    return 0;
  }
  uint event = sc->sc_ds->event;
  if (event) {
    WRITE_BAR1(sc, VMXNET3_BAR1_EVENT, event);
    if (event & VMXNET3_EVENT_LINK) vmxnet3_link_state(sc);
    if (event & (VMXNET3_EVENT_TQERROR | VMXNET3_EVENT_RQERROR))
      printf("%s: queue error tx %x rx %x\n", dev->name, sc->ts->error, sc->rs->error);
  }
  vmxnet3_rxintr(sc);
  vmxnet3_txintr(sc);
  vmxnet3_enable_intr(sc, 0);
  mtx_leave(&sc->lock);
  return 1;
}

static void vmxnet3_dma_init(struct vmxnet3_softc *sc) {
  struct vmxnet3_driver_shared *ds = sc->sc_ds;
  struct vmxnet3_txq_shared *ts = sc->ts;
  struct vmxnet3_rxq_shared *rs = sc->rs;
  uint64_t ds_pa = V2P(ds);
  memset(ds, 0, sizeof(*ds));
  memset(ts, 0, sizeof(*ts));
  memset(rs, 0, sizeof(*rs));
  ds->magic = VMXNET3_REV1_MAGIC;
  ds->version = VMXNET3_DRIVER_VERSION;
  ds->guest = VMXNET3_GOS_UNKNOWN | VMXNET3_GOS_64BIT;
  ds->vmxnet3_revision = 1;
  ds->upt_version = 1;
  ds->driver_data = ~0ULL;
  ds->queue_shared = V2P(ts);
  ds->queue_shared_len = sizeof(*ts) + sizeof(*rs);
  ds->mtu = ETHERMTU;
  ds->ntxqueue = ds->nrxqueue = 1;
  ds->automask = 1;
  ds->nintr = 1;
  ds->ictrl = VMXNET3_ICTRL_DISABLE_ALL;
  ds->modlevel[0] = UPT1_IMOD_ADAPTIVE;
  ds->rxmode = VMXNET3_RXMODE_UCAST | VMXNET3_RXMODE_BCAST | VMXNET3_RXMODE_ALLMULTI;
  ts->intr_threshold = 1;
  ts->cmd_ring = V2P(sc->tx.desc);
  ts->cmd_ring_len = ETH_DMA_COUNT;
  ts->comp_ring = V2P(sc->txcd);
  ts->comp_ring_len = ETH_DMA_COUNT;
  ts->driver_data = ~0ULL;
  ts->stopped = 1;
  rs->cmd_ring[0] = V2P(sc->rx[0].desc);
  rs->cmd_ring[1] = V2P(sc->rx[1].desc);
  rs->cmd_ring_len[0] = rs->cmd_ring_len[1] = ETH_DMA_COUNT;
  rs->comp_ring = V2P(sc->rxcd);
  rs->comp_ring_len = ETH_DMA_COUNT;
  rs->driver_data = ~0ULL;
  rs->stopped = 1;
  memset(sc->tx.desc, 0, PGSIZE);
  memset((void *)sc->txcd, 0, PGSIZE);
  memset((void *)sc->rxcd, 0, PGSIZE);
  sc->txprod = sc->txcons = sc->txnext = sc->rxnext = 0;
  sc->txgen = VMX_TX_GEN;
  sc->tcgen = VMX_TXC_GEN;
  sc->rcgen = VMX_RXC_GEN;
  for (uint rid = 0; rid < 2; rid++) {
    struct vmxnet3_rxdesc *ring = sc->rx[rid].desc;
    for (uint i = 0; i < ETH_DMA_COUNT; i++) {
      ring[i].rx_addr = V2P(sc->rx[rid].buf[i]);
      ring[i].rx_word2 = ETH_DMA_SIZE | VMX_RX_GEN | (rid << VMXNET3_RX_BTYPE_S);
      ring[i].rx_word3 = 0;
    }
  }
  __atomic_thread_fence(__ATOMIC_RELEASE);
  WRITE_BAR1(sc, VMXNET3_BAR1_DSL, (uint32_t)ds_pa);
  WRITE_BAR1(sc, VMXNET3_BAR1_DSH, ds_pa >> 32);
}

static int vmxnet3_init(struct device *dev) {
  struct vmxnet3_softc *sc = dev->driver_data;
  if (!(READ_BAR1(sc, VMXNET3_BAR1_VRRS) & 1) ||
      !(READ_BAR1(sc, VMXNET3_BAR1_UVRS) & 1)) return -1;
  WRITE_BAR1(sc, VMXNET3_BAR1_VRRS, 1);
  WRITE_BAR1(sc, VMXNET3_BAR1_UVRS, 1);
  WRITE_CMD(sc, VMXNET3_CMD_GET_MACL);
  uint macl = READ_BAR1(sc, VMXNET3_BAR1_CMD);
  WRITE_CMD(sc, VMXNET3_CMD_GET_MACH);
  uint mach = READ_BAR1(sc, VMXNET3_BAR1_CMD);
  memmove(sc->ifp.if_lladdr, &macl, 4);
  memmove(sc->ifp.if_lladdr + 4, &mach, 2);
  WRITE_BAR1(sc, VMXNET3_BAR1_MACL, macl);
  WRITE_BAR1(sc, VMXNET3_BAR1_MACH, mach);
  vmxnet3_disable_intr(sc, 0);
  vmxnet3_dma_init(sc);
  WRITE_BAR0(sc, VMXNET3_BAR0_RXH1(0), 0);
  WRITE_BAR0(sc, VMXNET3_BAR0_RXH2(0), 0);
  WRITE_CMD(sc, VMXNET3_CMD_ENABLE);
  if (READ_BAR1(sc, VMXNET3_BAR1_CMD)) {
    WRITE_CMD(sc, VMXNET3_CMD_DISABLE);
    return -1;
  }
  WRITE_CMD(sc, VMXNET3_CMD_SET_RXMODE);
  if (!sc->ifp.if_index) if_attach(&sc->ifp);
  mtx_enter(&sc->lock);
  sc->running = 1;
  sc->sc_ds->ictrl &= ~VMXNET3_ICTRL_DISABLE_ALL;
  vmxnet3_enable_intr(sc, 0);
  vmxnet3_link_state(sc);
  mtx_leave(&sc->lock);
  return 0;
}

static int vmxnet3_stop(struct device *dev) {
  struct vmxnet3_softc *sc = dev->driver_data;
  mtx_enter(&sc->lock);
  sc->running = 0;
  sc->sc_ds->ictrl |= VMXNET3_ICTRL_DISABLE_ALL;
  vmxnet3_disable_intr(sc, 0);
  WRITE_CMD(sc, VMXNET3_CMD_DISABLE);
  if_link_state_change(&sc->ifp, LINK_STATE_DOWN, 0);
  mtx_leave(&sc->lock);
  return 0;
}

static void vmxnet3_shutdown(struct device *dev) { vmxnet3_stop(dev); }

static int vmxnet3_match(struct device *dev) {
  return dev->pci.vendor_id == 0x15ad && dev->pci.device_id == 0x07b0 ? 100 : 0;
}

static int vmxnet3_attach(struct device *dev) {
  struct pci_device *p = &dev->pci;
  if (!dev->mmio_vaddr || dev->mmio_size < PGSIZE || !p->bar[1] ||
      p->bar_is_io[1] || p->bar_size[1] < PGSIZE) return -1;
  struct vmxnet3_softc *sc = malloc(sizeof(*sc), M_DEVBUF, M_WAITOK | M_ZERO);
  sc->bar0 = dev->mmio_vaddr;
  sc->bar1 = ioremap(p->bar[1], PGSIZE);
  mtx_init(&sc->lock, "vmx");
  strlcpy(sc->ifp.if_xname, dev->name, IFNAMSIZ);
  sc->ifp.if_mtu = ETHERMTU;
  sc->ifp.if_softc = sc;
  sc->ifp.if_transmit = vmxnet3_start;
  sc->ifp.if_link_state = LINK_STATE_DOWN;
  sc->sc_ds = (void *)page_alloc();
  sc->ts = (void *)page_alloc();
  sc->txcd = (void *)page_alloc();
  sc->rxcd = (void *)page_alloc();
  if (!sc->bar1 || !sc->sc_ds || !sc->ts || !sc->txcd || !sc->rxcd ||
      ether_dma_alloc(&sc->tx) || ether_dma_alloc(&sc->rx[0]) ||
      ether_dma_alloc(&sc->rx[1]) || driver_setup_intr_best(dev, PCI_INTR_MSI) < 0)
    goto fail;
  sc->rs = (void *)(sc->ts + 1);
  dev->driver_data = sc;
  if (!vmxnet3_init(dev)) return 0;
  dev->driver_data = NULL;
fail:
  ether_dma_free(&sc->tx);
  ether_dma_free(&sc->rx[0]);
  ether_dma_free(&sc->rx[1]);
  if (sc->sc_ds) page_free((char *)sc->sc_ds);
  if (sc->ts) page_free((char *)sc->ts);
  if (sc->txcd) page_free((char *)sc->txcd);
  if (sc->rxcd) page_free((char *)sc->rxcd);
  free(sc, M_DEVBUF);
  return -1;
}

static struct driver vmx_driver = {
  .name = "vmx", .bus_type = BUS_TYPE_PCI, .dev_type = DEVICE_TYPE_NET,
  .probe = vmxnet3_match, .attach = vmxnet3_attach, .intr = vmxnet3_intr,
  .detach = vmxnet3_stop, .shutdown = vmxnet3_shutdown,
  .suspend = vmxnet3_stop, .resume = vmxnet3_init,
};

void vmx_driver_init(void) { driver_register(&vmx_driver); }
