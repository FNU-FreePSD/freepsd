#include "board.h"
// QEMU virt, modern VirtIO MMIO transport, one synchronous split queue.
#include "defs.h"
#include "blockdev.h"
#include "buf.h"
#include "fs.h"
#include "memlayout.h"
#include "mmu.h"
#include "param.h"
#include "sleeplock.h"
#include <machine/cpu.h>
#include "rv.h"

enum {
  MAGIC = 0, VERSION = 4, DEVICE = 8, FEATURES = 0x10, FEATURE_SEL = 0x14,
  DRIVER_FEATURES = 0x20, DRIVER_SEL = 0x24, QUEUE_SEL = 0x30,
  QUEUE_MAX = 0x34, QUEUE_SIZE = 0x38, READY = 0x44, NOTIFY = 0x50,
  IRQ = 0x60, ACK = 0x64, STATUS = 0x70, DESC = 0x80, AVAIL = 0x90,
  USED = 0xa0, GENERATION = 0xfc, CAPACITY = 0x100
};
enum { QLEN = 8, NEXT = 1, WRITE = 2, IN = 0, OUT = 1, FLUSH = 4 };
enum { F_RO = 1 << 5, F_FLUSH = 1 << 9 };

static volatile uint32_t *regs;
static uint64_t sectors;
static struct sleeplock lock;
static int failed;
static struct mutex completion = MUTEX_INITIALIZER("vd0irq");
static uint64_t interrupts;

// Static buffers are physically contiguous in the kernel identity map.
// The device never sees a virtual heap address or a caller's stack.
static struct descriptor {
  uint64_t addr;
  uint32_t length;
  uint16_t flags, next;
} desc[QLEN] __aligned(16);
static struct {
  uint16_t flags, index, ring[QLEN];
} avail __aligned(2);
static volatile struct {
  uint16_t flags, index;
  struct { uint32_t id, length; } ring[QLEN];
} used __aligned(4);
static struct {
  uint32_t type, reserved;
  uint64_t sector;
} header;
static volatile uchar status;
static char data[MAXPHYS] __aligned(PGSIZE);

static inline void fence(void) {
  __asm__ volatile("fence iorw, iorw" ::: "memory");
}
static uint32_t rd(uint offset) {
  uint32_t v = regs[offset / 4];
  fence();
  return v;
}
static void wr(uint offset, uint32_t v) {
  fence();
  regs[offset / 4] = v;
  fence();
}
static void queue_addr(uint offset, uintptr_t pa) {
  wr(offset, pa);
  wr(offset + 4, pa >> 32);
}

static void interrupt(void) {
  uint pending = rd(IRQ);
  wr(ACK, pending);
  if (pending & 1) {
    mtx_enter(&completion);
    interrupts++;
    wakeup(&completion);
    mtx_leave(&completion);
  }
}

static int request(uint type, uint64_t sector, void *buf, uint bytes) {
  int result = -1;
  acquiresleep(&lock);
  if (failed)
    goto done;
  if (type == OUT)
    memcpy(data, buf, bytes);
  header.type = type;
  header.sector = sector;
  status = 0xff;
  desc[0] = (struct descriptor){V2P(&header), sizeof(header), NEXT, bytes ? 1 : 2};
  desc[1] = (struct descriptor){V2P(data), bytes, NEXT | (type == IN ? WRITE : 0), 2};
  desc[2] = (struct descriptor){V2P(&status), 1, WRITE, 0};
  uint slot = avail.index % QLEN;
  avail.ring[slot] = 0;
  fence();
  avail.index++;
  // Hold the interlock through notification and sleep setup. A completion
  // before the first sleep is visible through the device's used index.
  mtx_enter(&completion);
  wr(NOTIFY, 0);
  while (used.index != avail.index) {
    if (msleep(&completion, &completion, PRIBIO, "virtio", 5 * HZ) &&
        used.index != avail.index) {
      failed = 1;
      wr(STATUS, 0);
      mtx_leave(&completion);
      printf("vd0: queue timeout, stopping I/O\n");
      goto done;
    }
  }
  mtx_leave(&completion);
  fence();
  if (used.ring[slot].id || status || used.ring[slot].length !=
      (type == IN ? bytes + 1 : 1))
    goto done;
  if (type == IN)
    memcpy(buf, data, bytes);
  result = 0;
done:
  releasesleep(&lock);
  return result;
}

static void strategy(struct buf *b) {
  uint bytes = bufcount(b);
  uint64_t sector = b->blockno * (BSIZE / FNU_BLOCKDEV_SECTOR_SIZE);
  if (minor(b->dev) || !bytes || bytes > sizeof(data) ||
      bytes % FNU_BLOCKDEV_SECTOR_SIZE || sector >= sectors ||
      bytes / FNU_BLOCKDEV_SECTOR_SIZE > sectors - sector ||
      request(b->flags & B_DIRTY ? OUT : IN, sector, bufdata(b), bytes)) {
    b->flags |= B_ERROR;
    return;
  }
  b->flags = (b->flags | B_VALID) & ~B_DIRTY;
}
static uint64_t size(uint unit) { return unit ? 0 : sectors; }
static uint maxphys(uint unit) { return unit ? 0 : sizeof(data); }
static int flush(uint unit) { return unit ? -1 : request(FLUSH, 0, 0, 0); }
static int powerdown(uint unit) {
  (void)unit;
  printf("vd0: %lu completion interrupts\n", interrupts);
  wr(STATUS, 0);
  return 0;
}
static const struct blockdrv driver = {
    .name = "virtio-blk", .prefix = "vd", .units = 1, .size = size,
    .strategy = strategy, .maxphys = maxphys, .flush = flush, .powerdown = powerdown,
};

static int setup(int resume) {
  for (uint i = 0; i < board.slots; i++) {
    regs = (volatile uint32_t *)(VIRTIO_VA + i * PGSIZE);
    if (rd(MAGIC) != 0x74726976 || rd(DEVICE) != 2)
      continue;
    if (rd(VERSION) != 2)
      return -1;
    wr(STATUS, 0);
    uint64_t start = cpu_counter();
    while (rd(STATUS))
      if (cpu_counter() - start > TIMEBASE)
        return -1;
    wr(STATUS, 1); // ACKNOWLEDGE
    wr(STATUS, 3); // DRIVER
    wr(FEATURE_SEL, 0);
    if ((rd(FEATURES) & (F_RO | F_FLUSH)) != F_FLUSH)
      goto fail;
    wr(FEATURE_SEL, 1);
    if (!(rd(FEATURES) & 1)) // VIRTIO_F_VERSION_1
      goto fail;
    wr(DRIVER_SEL, 0);
    wr(DRIVER_FEATURES, F_FLUSH);
    wr(DRIVER_SEL, 1);
    wr(DRIVER_FEATURES, 1);
    wr(STATUS, 11); // FEATURES_OK
    if (!(rd(STATUS) & 8))
      goto fail;
    wr(QUEUE_SEL, 0);
    if (rd(READY) || rd(QUEUE_MAX) < QLEN)
      goto fail;
    wr(QUEUE_SIZE, QLEN);
    if (!resume)
      plic_enable(board.virtio[i].irq, interrupt);
    queue_addr(DESC, V2P(desc));
    queue_addr(AVAIL, V2P(&avail));
    queue_addr(USED, V2P(&used));
    wr(READY, 1);
    uint gen;
    do {
      gen = rd(GENERATION);
      sectors = rd(CAPACITY);
      sectors |= (uint64_t)rd(CAPACITY + 4) << 32;
    } while (gen != rd(GENERATION));
    if (!resume)
      initsleeplock(&lock, "vd0");
    if (!sectors || (!resume && !blockdev_register(&driver)))
      goto fail;
    wr(STATUS, 15); // DRIVER_OK
    printf("vd0: VirtIO MMIO, %lu sectors, IRQ %u\n", sectors, board.virtio[i].irq);
    return 0;
fail:
    wr(STATUS, rd(STATUS) | 128);
    return -1;
  }
  return -1;
}

int virtio_blk_init(void) { return setup(0); }

void rv_disk_resume(void) {
  // The reader used a different queue generation. The old queue was drained
  // before the snapshot and can be recreated with both indices at zero.
  avail.index = used.index = 0;
  if (setup(1))
    panic("hibernate: cannot restart disk");
}
