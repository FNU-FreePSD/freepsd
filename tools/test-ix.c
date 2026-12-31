/* Host-side checks only. The register array does not emulate a NIC.
 * After bmake, run from the project root:
 * clang -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections -no-pie \
 *   -fno-builtin -nostdinc -D_KERNEL -I. -Ikern -Ikern/net -Iobj/kern \
 *   tools/test-ix.c obj/kern/net/ix/ixgbe*.o -o obj/test-ix && obj/test-ix
 */
#include "memlayout.h"
#undef V2P
#define V2P(ptr) ((uintptr_t)(ptr))
#include "kern/net/ix/if_ix.c"

static struct ix_softc sc;
static struct device dev;
static uint32_t registers[0x20000 / 4];
static union ixgbe_adv_tx_desc tx[ETH_DMA_COUNT];
static union ixgbe_adv_rx_desc rx[ETH_DMA_COUNT];
static char buffers[ETH_DMA_COUNT][ETH_DMA_SIZE];
static uint received;

void panic(const char *fmt, ...) { __builtin_trap(); }
void delay(uint us) { __builtin_trap(); }
void mtx_enter(struct mutex *lock) {}
void mtx_leave(struct mutex *lock) {}
uint16_t pci_read16(uint b, uint d, uint f, uint off) { return 0; }
void if_input(struct ifnet *ifp, const void *buf, uint len) {
  if (len != 64 || buf != buffers[received % ETH_DMA_COUNT]) __builtin_trap();
  received++;
}

#define CHECK(expr) do { if (!(expr)) { printf("failed: %s\n", #expr); return 1; } } while (0)
int main(void) {
  const struct { uint16_t id; enum ixgbe_mac_type type; } cases[] = {
    {0x10fb, ixgbe_mac_82599EB}, {0x1507, ixgbe_mac_82599EB},
    {0x154d, ixgbe_mac_82599EB}, {0x1528, ixgbe_mac_X540},
    {0x1560, ixgbe_mac_X540}, {0x1563, ixgbe_mac_X550}, {0x15d1, ixgbe_mac_X550}
  };
  dev.pci.vendor_id = 0x8086;
  for (uint i = 0; i < nitems(cases); i++) {
    dev.pci.device_id = cases[i].id;
    CHECK(ix_probe(&dev));
    memset(&sc, 0, sizeof(sc));
    sc.os.mem = (void *)registers;
    sc.os.pci = &dev.pci;
    sc.hw.back = &sc.os;
    sc.hw.vendor_id = dev.pci.vendor_id;
    sc.hw.device_id = dev.pci.device_id;
    CHECK(ixgbe_init_shared_code(&sc.hw) == 0);
    CHECK(sc.hw.mac.type == cases[i].type);
    CHECK(sc.hw.mac.ops.init_hw && sc.hw.eeprom.ops.validate_checksum &&
          sc.hw.mac.ops.check_link && sc.hw.mac.ops.setup_link && sc.hw.mac.ops.enable_rx_dma &&
          sc.hw.mac.ops.disable_rx && sc.hw.mac.ops.get_link_capabilities);
  }
  dev.pci.device_id = 0x100e;
  CHECK(!ix_probe(&dev));
  sc.tx.desc = tx;
  sc.rx.desc = rx;
  sc.ifp.if_softc = &sc;
  sc.running = 1;
  char frame[64] = {1};
  for (uint i = 0; i < ETH_DMA_COUNT; i++)
    sc.tx.buf[i] = sc.rx.buf[i] = buffers[i];
  for (uint n = 0; n < 3 * ETH_DMA_COUNT; n++) {
    uint i = n % ETH_DMA_COUNT;
    CHECK(ix_transmit(&sc.ifp, frame, sizeof(frame)) == 0);
    CHECK(tx[i].read.buffer_addr == V2P(buffers[i]) && buffers[i][0] == 1);
    CHECK(IXGBE_READ_REG(&sc.hw, IXGBE_TDT(0)) == (i + 1) % ETH_DMA_COUNT);
    tx[i].wb.status = IXGBE_TXD_STAT_DD;
    rx[i].wb.upper.length = sizeof(frame);
    rx[i].wb.upper.status_error = IXGBE_RXD_STAT_DD | IXGBE_RXD_STAT_EOP;
    ix_rxeof(&sc);
    CHECK(received == n + 1 && rx[i].read.pkt_addr == V2P(buffers[i]));
  }
  rx[0].wb.upper.status_error = IXGBE_RXD_STAT_DD | IXGBE_RXD_STAT_EOP | IXGBE_RXDADV_ERR_RXE;
  ix_rxeof(&sc);
  CHECK(sc.ifp.if_iqdrops == 1);
  for (uint i = 1; i < ETH_DMA_COUNT; i++)
    CHECK(ix_transmit(&sc.ifp, frame, sizeof(frame)) == 0);
  CHECK(ix_transmit(&sc.ifp, frame, sizeof(frame)) < 0);
  printf("ix PCI dispatch and descriptor checks passed\n");
  return 0;
}
