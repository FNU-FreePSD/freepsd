#include "defs.h"
#include "net/if.h"
#include "mutex.h"
#include "rv.h"
#include "vio.h"

// VERSION_1 uses a 12-byte header even without mergeable RX buffers.
enum { HDR = 12 };
static struct vio nic;
static struct ifnet iface;
static struct vqueue rx, tx;
static uchar incoming[VQ_N][HDR + ETHER_MAX_LEN];
static uchar outgoing[VQ_N][HDR + ETHER_MAX_LEN];
static struct mutex txlock = MUTEX_INITIALIZER("vnet");
static uint busy;

static int transmit(struct ifnet *ifp, const void *frame, uint len) {
  (void)ifp;
  if (len > ETHER_MAX_LEN)
    return -1;
  mtx_enter(&txlock);
  while (tx.consumed != tx.used.idx) {
    vio_fence();
    uint id = tx.used.ring[tx.consumed++ % VQ_N].id;
    if (id < VQ_N)
      busy &= ~(1U << id);
  }
  if (busy == ~0U) {
    mtx_leave(&txlock);
    return -1;
  }
  uint id = __builtin_ctz(~busy);
  busy |= 1U << id;
  memcpy(outgoing[id] + HDR, frame, len);
  tx.desc[id] = (struct vdesc){V2P(outgoing[id]), HDR + len, 0, 0};
  vio_submit(&tx, id);
  vio_write(&nic, 0x50, 1);
  mtx_leave(&txlock);
  return 0;
}

static void receive(void) {
  vio_write(&nic, 0x64, vio_read(&nic, 0x60));
  ushort start = rx.consumed;
  while (rx.consumed != rx.used.idx) {
    vio_fence();
    uint pos = rx.consumed++ % VQ_N;
    uint id = rx.used.ring[pos].id, len = rx.used.ring[pos].len;
    if (id >= VQ_N)
      continue;
    if (len > HDR && len <= sizeof(incoming[id]))
      if_input(&iface, incoming[id] + HDR, len - HDR);
    vio_submit(&rx, id);
  }
  if (start != rx.consumed)
    vio_write(&nic, 0x50, 0);
}

static void setup(int resume) {
  if (vio_open(&nic, 1, 1U << 5) || vio_queue(&nic, 0, &rx) || vio_queue(&nic, 1, &tx))
    return;
  strlcpy(iface.if_xname, "vtnet0", sizeof(iface.if_xname));
  for (int i = 0; i < 6; i++)
    iface.if_lladdr[i] = ((volatile uchar *)nic.regs)[0x100 + i];
  iface.if_mtu = ETHERMTU;
  iface.if_transmit = transmit;
  iface.if_link_state = LINK_STATE_UP;
  tx.avail.flags = 1;
  for (uint i = 0; i < VQ_N; i++) {
    rx.desc[i] = (struct vdesc){V2P(incoming[i]), sizeof(incoming[i]), VQ_WRITE, 0};
    vio_submit(&rx, i);
  }
  if (!resume)
    plic_enable(nic.irq, receive);
  vio_write(&nic, 0x70, 15);
  if (!resume)
    if_attach(&iface);
  vio_write(&nic, 0x50, 0);
}

void rv_net_init(void) { setup(0); }

void rv_net_resume(void) {
  if (!iface.if_transmit)
    return;
  busy = 0;
  memset(&rx, 0, sizeof(rx));
  memset(&tx, 0, sizeof(tx));
  setup(1);
  if (!(vio_read(&nic, 0x70) & 4))
    panic("hibernate: cannot restart network");
}
