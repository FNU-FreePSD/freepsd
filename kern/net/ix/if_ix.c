/*	$OpenBSD: if_ix.c,v 1.232 2026/12/15 13:23:23 bluhm Exp $	*/

/******************************************************************************

  Copyright (c) 2001-2013, Intel Corporation
  All rights reserved.

  Redistribution and use in source and binary forms, with or without
  modification, are permitted provided that the following conditions are met:

   1. Redistributions of source code must retain the above copyright notice,
      this list of conditions and the following disclaimer.

   2. Redistributions in binary form must reproduce the above copyright
      notice, this list of conditions and the following disclaimer in the
      documentation and/or other materials provided with the distribution.

   3. Neither the name of the Intel Corporation nor the names of its
      contributors may be used to endorse or promote products derived from
      this software without specific prior written permission.

  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
  AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
  IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
  ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
  LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
  CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
  SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
  INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
  CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
  ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
  POSSIBILITY OF SUCH DAMAGE.

******************************************************************************/
/* FreeBSD: src/sys/dev/ixgbe/ixgbe.c 251964 Jun 18 21:28:19 2013 UTC */

/* OpenProninx port of ix. One advanced descriptor queue pair, MSI/INTx.
 * Use OpenBSD shared code for the MAC, PHY, EEPROM and link negotiation. */
#include "ixgbe.h"
#include "driver.h"
#include "callout.h"
#include "malloc.h"
#include "param.h"
#include "ether_dma.h"

struct ix_softc {
  struct ixgbe_hw hw;
  struct ixgbe_osdep os;
  struct ifnet ifp;
  struct mutex lock;
  struct callout timer;
  struct ether_dma tx, rx;
  uint producer, consumer, next;
  int running, fragment;
};

_Static_assert(sizeof(union ixgbe_adv_tx_desc) == 16, "TX descriptor");
_Static_assert(sizeof(union ixgbe_adv_rx_desc) == 16, "RX descriptor");

uint16_t ixgbe_read_pci_cfg(struct ixgbe_hw *hw, uint32_t reg) {
  struct pci_device *p = ((struct ixgbe_osdep *)hw->back)->pci;
  return pci_read16(p->bus, p->device, p->function, reg);
}

void ixgbe_write_pci_cfg(struct ixgbe_hw *hw, uint32_t reg, uint16_t val) {
  struct pci_device *p = ((struct ixgbe_osdep *)hw->back)->pci;
  pci_write16(p->bus, p->device, p->function, reg, val);
}

static int ix_probe(struct device *dev) {
  if (dev->pci.vendor_id != 0x8086) return 0;
  switch (dev->pci.device_id) {
  case IXGBE_DEV_ID_82599_SFP:
  case IXGBE_DEV_ID_82599_SFP_EM:
  case IXGBE_DEV_ID_82599_SFP_SF2:
  case IXGBE_DEV_ID_X540T:
  case IXGBE_DEV_ID_X540T1:
  case IXGBE_DEV_ID_X550T:
  case IXGBE_DEV_ID_X550T1:
    return 100;
  }
  return 0;
}

static int ix_transmit(struct ifnet *ifp, const void *frame, uint len) {
  struct ix_softc *sc = ifp->if_softc;
  volatile union ixgbe_adv_tx_desc *ring = sc->tx.desc;
  if (len > ETHER_MAX_LEN) return -1;
  mtx_enter(&sc->lock);
  uint i = sc->producer, next = (i + 1) % ETH_DMA_COUNT;
  while (sc->consumer != i && (ring[sc->consumer].wb.status & IXGBE_TXD_STAT_DD))
    sc->consumer = (sc->consumer + 1) % ETH_DMA_COUNT;
  if (!sc->running || next == sc->consumer) {
    mtx_leave(&sc->lock);
    return -1;
  }
  memmove(sc->tx.buf[i], frame, len);
  ring[i].read.buffer_addr = V2P(sc->tx.buf[i]);
  ring[i].read.cmd_type_len = IXGBE_ADVTXD_DTYP_DATA | IXGBE_ADVTXD_DCMD_DEXT |
      IXGBE_ADVTXD_DCMD_IFCS | IXGBE_ADVTXD_DCMD_EOP | IXGBE_ADVTXD_DCMD_RS | len;
  ring[i].read.olinfo_status = len << IXGBE_ADVTXD_PAYLEN_SHIFT;
  sc->producer = next;
  __atomic_thread_fence(__ATOMIC_RELEASE);
  IXGBE_WRITE_REG(&sc->hw, IXGBE_TDT(0), next);
  mtx_leave(&sc->lock);
  return 0;
}

static void ix_rxeof(struct ix_softc *sc) {
  volatile union ixgbe_adv_rx_desc *ring = sc->rx.desc;
  uint count = 0;
  while (count < ETH_DMA_COUNT) {
    uint i = sc->next;
    uint status = ring[i].wb.upper.status_error;
    if (!(status & IXGBE_RXD_STAT_DD)) break;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    uint len = ring[i].wb.upper.length;
    if ((status & IXGBE_RXD_STAT_EOP) && !sc->fragment &&
        !(status & IXGBE_RXDADV_ERR_FRAME_ERR_MASK) && len <= ETHER_MAX_LEN)
      if_input(&sc->ifp, sc->rx.buf[i], len);
    else
      __atomic_fetch_add(&sc->ifp.if_iqdrops, 1, __ATOMIC_RELAXED);
    sc->fragment = !(status & IXGBE_RXD_STAT_EOP);
    ring[i].read.hdr_addr = 0;
    ring[i].read.pkt_addr = V2P(sc->rx.buf[i]);
    sc->next = (i + 1) % ETH_DMA_COUNT;
    count++;
  }
  if (count) {
    __atomic_thread_fence(__ATOMIC_RELEASE);
    IXGBE_WRITE_REG(&sc->hw, IXGBE_RDT(0), (sc->next + ETH_DMA_COUNT - 1) % ETH_DMA_COUNT);
  }
}

static int ix_intr(struct device *dev) {
  struct ix_softc *sc = dev->driver_data;
  if (!sc) return 0;
  mtx_enter(&sc->lock);
  uint cause = sc->running ? IXGBE_READ_REG(&sc->hw, IXGBE_EICR) : 0;
  int handled = cause && cause != 0xffffffff;
  if (handled) ix_rxeof(sc);
  mtx_leave(&sc->lock);
  return handled;
}

static void ix_tick(void *arg) {
  struct ix_softc *sc = arg;
  ixgbe_link_speed speed = 0;
  bool up = false;
  mtx_enter(&sc->lock);
  if (sc->running) {
    ix_rxeof(sc);
    sc->hw.mac.ops.check_link(&sc->hw, &speed, &up, false);
    uint mbps = speed == IXGBE_LINK_SPEED_10GB_FULL ? 10000 :
                speed == IXGBE_LINK_SPEED_5GB_FULL ? 5000 :
                speed == IXGBE_LINK_SPEED_2_5GB_FULL ? 2500 :
                speed == IXGBE_LINK_SPEED_1GB_FULL ? 1000 :
                speed == IXGBE_LINK_SPEED_100_FULL ? 100 : 10;
    if_link_state_change(&sc->ifp, up ? LINK_STATE_FULL_DUPLEX : LINK_STATE_DOWN,
                         up ? mbps * 1000000ULL : 0);
    callout_reset(&sc->timer, HZ, ix_tick, sc);
  }
  mtx_leave(&sc->lock);
}

/* ixgbe_initialize_transmit_units and ixgbe_initialize_receive_units,
 * restricted to queue zero, no offloads or jumbo frames. */
static void ix_queues(struct ix_softc *sc) {
  struct ixgbe_hw *hw = &sc->hw;
  uint64_t tdba = V2P(sc->tx.desc), rdba = V2P(sc->rx.desc);
  union ixgbe_adv_rx_desc *ring = sc->rx.desc;
  sc->producer = sc->consumer = sc->next = sc->fragment = 0;
  memset(sc->tx.desc, 0, PGSIZE);
  memset(sc->rx.desc, 0, PGSIZE);
  for (uint i = 0; i < ETH_DMA_COUNT; i++)
    ring[i].read.pkt_addr = V2P(sc->rx.buf[i]);
  IXGBE_WRITE_REG(hw, IXGBE_TDBAL(0), (uint32_t)tdba);
  IXGBE_WRITE_REG(hw, IXGBE_TDBAH(0), tdba >> 32);
  IXGBE_WRITE_REG(hw, IXGBE_TDLEN(0), PGSIZE);
  IXGBE_WRITE_REG(hw, IXGBE_TDH(0), 0);
  IXGBE_WRITE_REG(hw, IXGBE_TDT(0), 0);
  uint txctrl = IXGBE_READ_REG(hw, IXGBE_DCA_TXCTRL_82599(0));
  IXGBE_WRITE_REG(hw, IXGBE_DCA_TXCTRL_82599(0), txctrl & ~IXGBE_DCA_TXCTRL_DESC_WRO_EN);
  IXGBE_WRITE_REG(hw, IXGBE_DMATXCTL, IXGBE_READ_REG(hw, IXGBE_DMATXCTL) | IXGBE_DMATXCTL_TE);
  hw->mac.ops.disable_rx(hw);
  uint fctrl = IXGBE_READ_REG(hw, IXGBE_FCTRL);
  IXGBE_WRITE_REG(hw, IXGBE_FCTRL, fctrl | IXGBE_FCTRL_BAM | IXGBE_FCTRL_MPE);
  IXGBE_WRITE_REG(hw, IXGBE_HLREG0, IXGBE_READ_REG(hw, IXGBE_HLREG0) | IXGBE_HLREG0_RXCRCSTRP);
  uint rdrxctl = IXGBE_READ_REG(hw, IXGBE_RDRXCTL);
  rdrxctl &= ~IXGBE_RDRXCTL_RSCFRSTSIZE;
  rdrxctl |= IXGBE_RDRXCTL_RSCACKC | IXGBE_RDRXCTL_FCOE_WRFIX | IXGBE_RDRXCTL_CRCSTRIP;
  IXGBE_WRITE_REG(hw, IXGBE_RDRXCTL, rdrxctl);
  IXGBE_WRITE_REG(hw, IXGBE_RDBAL(0), (uint32_t)rdba);
  IXGBE_WRITE_REG(hw, IXGBE_RDBAH(0), rdba >> 32);
  IXGBE_WRITE_REG(hw, IXGBE_RDLEN(0), PGSIZE);
  IXGBE_WRITE_REG(hw, IXGBE_SRRCTL(0), IXGBE_SRRCTL_DESCTYPE_ADV_ONEBUF |
                  (ETH_DMA_SIZE >> IXGBE_SRRCTL_BSIZEPKT_SHIFT));
  IXGBE_WRITE_REG(hw, IXGBE_RDH(0), 0);
  IXGBE_WRITE_REG(hw, IXGBE_RDT(0), 0);
  IXGBE_WRITE_REG(hw, IXGBE_TXDCTL(0), IXGBE_TXDCTL_ENABLE | (1 << 16) | (1 << 8) | 16);
  IXGBE_WRITE_REG(hw, IXGBE_RXDCTL(0), IXGBE_RXDCTL_ENABLE);
  for (int i = 0; i < 10; i++) {
    if (IXGBE_READ_REG(hw, IXGBE_RXDCTL(0)) & IXGBE_RXDCTL_ENABLE) break;
    delay(1000);
  }
  IXGBE_WRITE_REG(hw, IXGBE_RDT(0), ETH_DMA_COUNT - 1);
  hw->mac.ops.enable_rx_dma(hw, IXGBE_READ_REG(hw, IXGBE_RXCTRL) | IXGBE_RXCTRL_RXEN);
}

static int ix_init(struct device *dev) {
  struct ix_softc *sc = dev->driver_data;
  struct ixgbe_hw *hw = &sc->hw;
  ixgbe_link_speed speeds;
  bool negotiate;
  int error = ixgbe_init_hw(hw);
  if (error || ixgbe_validate_mac_addr(hw->mac.addr)) {
    printf("%s: hardware initialization failed (%d), check PHY or SFP+ module\n", dev->name, error);
    return -1;
  }
  IXGBE_WRITE_REG(hw, IXGBE_EIMC, ~0U);
  if (hw->mac.ops.enable_tx_laser) hw->mac.ops.enable_tx_laser(hw);
  if (hw->phy.ops.set_phy_power) hw->phy.ops.set_phy_power(hw, true);
  error = hw->mac.ops.get_link_capabilities(hw, &speeds, &negotiate);
  if (!error) error = hw->mac.ops.setup_link(hw, speeds, false);
  if (error) {
    printf("%s: link configuration failed (%d)\n", dev->name, error);
    if (hw->mac.ops.disable_tx_laser) hw->mac.ops.disable_tx_laser(hw);
    hw->mac.ops.stop_adapter(hw);
    return -1;
  }
  /* Hand control of the port from management firmware to the driver. */
  IXGBE_WRITE_REG(hw, IXGBE_CTRL_EXT,
                  IXGBE_READ_REG(hw, IXGBE_CTRL_EXT) | IXGBE_CTRL_EXT_DRV_LOAD);
  ix_queues(sc);
  IXGBE_WRITE_REG(hw, IXGBE_IVAR(0), IXGBE_IVAR_ALLOC_VAL);
  IXGBE_WRITE_REG(hw, IXGBE_EITR(0), 128);
  (void)IXGBE_READ_REG(hw, IXGBE_EICR);
  if (!sc->ifp.if_index) {
    memmove(sc->ifp.if_lladdr, hw->mac.addr, ETHER_ADDR_LEN);
    if_attach(&sc->ifp);
  }
  mtx_enter(&sc->lock);
  sc->running = 1;
  IXGBE_WRITE_REG(hw, IXGBE_EIMS, 1);
  mtx_leave(&sc->lock);
  ix_tick(sc);
  return 0;
}

static int ix_stop(struct device *dev) {
  struct ix_softc *sc = dev->driver_data;
  struct ixgbe_hw *hw = &sc->hw;
  mtx_enter(&sc->lock);
  sc->running = 0;
  IXGBE_WRITE_REG(hw, IXGBE_EIMC, ~0U);
  mtx_leave(&sc->lock);
  callout_stop(&sc->timer);
  hw->mac.ops.stop_adapter(hw);
  if (hw->mac.ops.disable_tx_laser) hw->mac.ops.disable_tx_laser(hw);
  IXGBE_WRITE_REG(hw, IXGBE_CTRL_EXT,
                  IXGBE_READ_REG(hw, IXGBE_CTRL_EXT) & ~IXGBE_CTRL_EXT_DRV_LOAD);
  if_link_state_change(&sc->ifp, LINK_STATE_DOWN, 0);
  return 0;
}

static void ix_shutdown(struct device *dev) { ix_stop(dev); }

static int ix_attach(struct device *dev) {
  struct pci_device *p = &dev->pci;
  if (!dev->mmio_vaddr || dev->mmio_paddr != p->bar[0] || dev->mmio_size < 0x20000)
    return -1;
  struct ix_softc *sc = malloc(sizeof(*sc), M_DEVBUF, M_WAITOK | M_ZERO);
  struct ixgbe_hw *hw = &sc->hw;
  sc->os.mem = dev->mmio_vaddr;
  sc->os.pci = p;
  hw->back = &sc->os;
  hw->vendor_id = p->vendor_id;
  hw->device_id = p->device_id;
  hw->revision_id = pci_read8(p->bus, p->device, p->function, 8);
  hw->subsystem_vendor_id = pci_read16(p->bus, p->device, p->function, 0x2c);
  hw->subsystem_device_id = pci_read16(p->bus, p->device, p->function, 0x2e);
  hw->fc.requested_mode = ixgbe_fc_none;
  mtx_init(&sc->lock, "ix");
  callout_init(&sc->timer);
  strlcpy(sc->ifp.if_xname, dev->name, IFNAMSIZ);
  sc->ifp.if_softc = sc;
  sc->ifp.if_mtu = ETHERMTU;
  sc->ifp.if_link_state = LINK_STATE_DOWN;
  sc->ifp.if_transmit = ix_transmit;
  uint16_t csum;
  if (ixgbe_init_shared_code(hw) || hw->eeprom.ops.validate_checksum(hw, &csum) < 0) {
    printf("%s: unsupported hardware or invalid EEPROM checksum\n", dev->name);
    goto fail;
  }
  if (ether_dma_alloc(&sc->rx) || ether_dma_alloc(&sc->tx) ||
      driver_setup_intr_best(dev, PCI_INTR_MSI) < 0) goto fail;
  dev->driver_data = sc;
  if (!ix_init(dev)) return 0;
  dev->driver_data = NULL;
fail:
  ether_dma_free(&sc->rx);
  ether_dma_free(&sc->tx);
  free(sc, M_DEVBUF);
  return -1;
}

static struct driver ix_driver = {
  .name = "ix", .bus_type = BUS_TYPE_PCI, .dev_type = DEVICE_TYPE_NET,
  .probe = ix_probe, .attach = ix_attach, .intr = ix_intr, .detach = ix_stop,
  .shutdown = ix_shutdown, .suspend = ix_stop, .resume = ix_init,
};

void ix_driver_init(void) { driver_register(&ix_driver); }
