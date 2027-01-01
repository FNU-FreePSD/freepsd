// QEMU virt S-mode pflash. OpenSBI passes hart and FDT in a0 and a1.
#include "board.h"
#include "inc/string.h"
#include <machine/memlayout.h>

static volatile uint *regs;
static struct desc {
  ulong addr;
  uint size;
  ushort flags, next;
} queue[8] __attribute__((aligned(16)));
static struct { ushort flags, idx, ring[8]; } avail;
static volatile struct {
  ushort flags, idx;
  struct { uint id, len; } ring[8];
} used;
static struct { uint op, reserved; ulong sector; } request;
static volatile uchar status;
static uchar block[16384] __attribute__((aligned(512)));

static void puts_sbi(const char *s) {
  while (*s) {
    register ulong id __asm__("a7") = 1;
    register ulong ch __asm__("a0") = *s++;
    __asm__ volatile("ecall" : "+r"(ch) : "r"(id) : "memory");
  }
}

static ulong now(void) {
  ulong t;
  __asm__ volatile("rdtime %0" : "=r"(t));
  return t;
}

static void fence(void) { __asm__ volatile("fence iorw,iorw" ::: "memory"); }
static void wr(uint off, uint val) { fence(); regs[off / 4] = val; fence(); }
static uint rd(uint off) { uint v = regs[off / 4]; fence(); return v; }

static int reset(void) {
  wr(0x70, 0);
  ulong start = now();
  while (rd(0x70))
    if (now() - start > timebase)
      return -1;
  return 0;
}

static int init(void) {
  if (rd(4) != 2 || reset())
    return -1;
  wr(0x70, 1);
  wr(0x70, 3);
  wr(0x14, 1);
  if (!(rd(0x10) & 1))
    return -1;
  wr(0x24, 0);
  wr(0x20, 0);
  wr(0x24, 1);
  wr(0x20, 1);
  wr(0x70, 11);
  if (!(rd(0x70) & 8))
    return -1;
  wr(0x30, 0);
  if (rd(0x34) < 8)
    return -1;
  wr(0x38, 8);
  ulong addr[] = {(ulong)queue, (ulong)&avail, (ulong)&used};
  for (uint i = 0; i < 3; i++) {
    wr(0x80 + 16*i, addr[i]);
    wr(0x84 + 16*i, addr[i] >> 32);
  }
  avail.flags = 1;
  wr(0x44, 1);
  wr(0x70, 15);
  return 0;
}

static int read_blocks(ulong sector, uint bytes) {
  request.sector = sector;
  status = 255;
  queue[0] = (struct desc){(ulong)&request, sizeof(request), 1, 1};
  queue[1] = (struct desc){(ulong)block, bytes, 3, 2};
  queue[2] = (struct desc){(ulong)&status, 1, 2, 0};
  fence();
  avail.idx++;
  wr(0x50, 0);
  ulong start = now();
  while (used.idx != avail.idx)
    if (now() - start > 3 * timebase)
      return -1;
  fence();
  return status ? -1 : 0;
}

static uint crc(const uchar *p, uint n) {
  uint v = ~0U;
  while (n--) {
    v ^= *p++;
    for (int i = 0; i < 8; i++)
      v = (v >> 1) ^ (0xedb88320U & -(v & 1));
  }
  return ~v;
}

static int load(ulong limit) {
  ulong sectors = rd(0x100) | ((ulong)rd(0x104) << 32);
  if (read_blocks(1, 512) || memcmp(block, "EFI PART", 8))
    return -1;
  uint *h = (uint *)block;
  uint check = h[4], entries_crc = h[22];
  h[4] = 0;
  if (h[3] != 92 || check != crc(block, 92) || ((ulong *)block)[9] != 2 ||
      h[20] != 128 || h[21] != 128 || read_blocks(2, sizeof(block)) ||
      entries_crc != crc(block, sizeof(block)))
    return -1;
  ulong first = 0, last = 0;
  for (uint i = 0; i < sizeof(block); i += 128) {
    if (memcmp(block + i + 56, u"fnu-boot", 18))
      continue;
    first = ((ulong *)(block + i))[4];
    last = ((ulong *)(block + i))[5];
    break;
  }
  if (first < 34 || first >= last || last >= sectors || read_blocks(first, 512) ||
      memcmp(block, "FREEPSDR", 8))
    return -1;
  uint size = h[2], expected = h[3];
  if (!size || limit <= KERNLINK || size > limit - KERNLINK ||
      (size + 511UL) / 512 > last - first)
    return -1;
  uchar *out = (uchar *)KERNLINK;
  for (uint pos = 0; pos < size;) {
    uint n = size - pos > sizeof(block) ? sizeof(block) : size - pos;
    if (read_blocks(first + 1 + pos / 512, (n + 511) & ~511U))
      return -1;
    memcpy(out + pos, block, n);
    pos += n;
  }
  return crc(out, size) == expected ? 0 : -1;
}

void flash_boot(ulong hart, const void *dtb) {
  puts_sbi("FreePSD pflash\r\n");
  if (!rv_fdt(dtb, 2UL << 20, hart)) {
    for (uint i = 0; i < board.slots; i++) {
      regs = (volatile uint *)board.virtio[i].base;
      if (rd(0) != 0x74726976 || rd(8) != 2)
        continue;
      ulong limit = (ulong)dtb < ram_end ? (ulong)dtb : ram_end;
      if (init() || load(limit) || reset())
        break;
      puts_sbi("Booting fnu-boot from disk\r\n");
      __asm__ volatile("fence.i" ::: "memory");
      ((void (*)(ulong, const void *))KERNLINK)(hart, dtb);
    }
  }
  puts_sbi("No valid FreePSD boot partition\r\n");
  for (;;)
    __asm__ volatile("wfi");
}
