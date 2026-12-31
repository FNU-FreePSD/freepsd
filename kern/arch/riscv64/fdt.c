// Flattened Device Tree v17, QEMU virt with a flat, identity-mapped SoC bus.
// Copy all results before page_init reclaims the original blob.
#include "inc/string.h"
#include <machine/memlayout.h>
#include "board.h"

struct rv_board board;
uintptr_t ram_end;
ulong timebase;

static uint cell(const uchar *p) {
  return (uint)p[0] << 24 | (uint)p[1] << 16 | (uint)p[2] << 8 | p[3];
}
static ulong number(const uchar *p, uint cells) {
  return cells == 1 ? cell(p) : ((ulong)cell(p) << 32) | cell(p + 4);
}
static const uchar *zero(const uchar *p, const uchar *end) {
  while (p < end && *p)
    p++;
  return p < end ? p : 0;
}
static int matches(const uchar *p, uint len, const char *name) {
  const uchar *end = p + len;
  while (p < end) {
    const uchar *q = zero(p, end);
    if (!q)
      return 0;
    if (!strcmp((const char *)p, name))
      return 1;
    p = q + 1;
  }
  return 0;
}

struct node {
  uint ac, sc, reglen, irq, phandle, intc;
  int disabled, cpu, memory, plic, virtio, controller, reserved;
  const uchar *reg, *contexts;
  uint ctxlen;
};

int rv_fdt(const void *blob, size_t available, ulong boot) {
  const uchar *b = blob;
  board = (struct rv_board){0};
  ram_end = timebase = 0;
  if (!b || available < 40 || cell(b) != 0xd00dfeed || cell(b + 20) < 17)
    return -1;
  uint size = cell(b + 4), st = cell(b + 8), strings = cell(b + 12);
  uint slen = cell(b + 32), len = cell(b + 36);
  if (size < 40 || size > available || st < 40 || st > size || (st & 3) ||
      len > size - st || strings > size || slen > size - strings)
    return -1;
  // Reject reservations the contiguous allocator cannot safely represent.
  uint reserve = cell(b + 16);
  if (reserve < 40 || (reserve & 7))
    return -1;
  for (;; reserve += 16) {
    if (reserve > size - 16)
      return -1;
    ulong base = number(b + reserve, 2), bytes = number(b + reserve + 8, 2);
    if (!base && !bytes)
      break;
    if (bytes > ~base || base + bytes > RAM_BASE + (1UL << 21))
      return -1;
  }
  const uchar *p = b + st, *end = p + len, *contexts = 0;
  struct node stack[24];
  uint depth = 0, ctxlen = 0, boot_intc = 0;
  ulong mask = 0, plic_size = 0;
  board.count = 1;
  board.hart[0] = boot;
  while (end - p >= 4) {
    uint token = cell(p);
    p += 4;
    if (token == 4)
      continue;
    if (token == 9) {
      if (depth || !ram_end || timebase < 100 || !boot_intc || !board.plic)
        return -1;
      for (uint i = 0; i + 8 <= ctxlen; i += 8)
        if (cell(contexts + i) == boot_intc && cell(contexts + i + 4) == 9) {
          board.context = i / 8;
          return board.context < 512 && plic_size >= 0x201000 + board.context * 4096 ? 0 : -1;
        }
      return -1;
    }
    if (token == 1) {
      const uchar *q = zero(p, end);
      if (!q || depth == 24)
        return -1;
      uint bytes = (q - p + 4) & ~3U;
      if (end - p < bytes)
        return -1;
      stack[depth] = (struct node){.ac = 2, .sc = 1,
          .disabled = depth && stack[depth - 1].disabled,
          .reserved = !strcmp((const char *)p, "reserved-memory")};
      depth++;
      p += bytes;
      continue;
    }
    if (!depth)
      return -1;
    struct node *n = &stack[depth - 1];
    if (token == 3) {
      if (end - p < 8)
        return -1;
      uint bytes = cell(p), off = cell(p + 4);
      p += 8;
      if (off >= slen || !zero(b + strings + off, b + strings + slen) ||
          bytes > end - p || ((bytes + 3) & ~3U) > end - p)
        return -1;
      const char *key = (const char *)b + strings + off;
      if (!strcmp(key, "reg")) {
        n->reg = p;
        n->reglen = bytes;
      } else if (!strcmp(key, "interrupts-extended")) {
        n->contexts = p;
        n->ctxlen = bytes;
      } else if (!strcmp(key, "compatible")) {
        n->controller = matches(p, bytes, "riscv,cpu-intc");
        n->plic = matches(p, bytes, "riscv,plic0") || matches(p, bytes, "sifive,plic-1.0.0");
        n->virtio = matches(p, bytes, "virtio,mmio");
      } else if (!strcmp(key, "device_type")) {
        n->cpu = matches(p, bytes, "cpu");
        n->memory = matches(p, bytes, "memory");
      } else if (!strcmp(key, "status")) {
        n->disabled |= !matches(p, bytes, "okay") && !matches(p, bytes, "ok");
      } else if (bytes == 4) {
        uint value = cell(p);
        if (!strcmp(key, "#address-cells")) n->ac = value;
        if (!strcmp(key, "#size-cells")) n->sc = value;
        if (!strcmp(key, "interrupts")) n->irq = value;
        if (!strcmp(key, "phandle")) n->phandle = value;
        if (!strcmp(key, "timebase-frequency")) timebase = value;
      }
      p += (bytes + 3) & ~3U;
      continue;
    }
    if (token != 2)
      return -1;
    if (!--depth || n->disabled)
      continue;
    struct node *parent = &stack[depth - 1];
    if (n->controller)
      parent->intc = n->phandle;
    if (!n->cpu && !n->memory && !n->plic && !n->virtio && !parent->reserved)
      continue;
    uint ac = parent->ac, sc = parent->sc;
    if (!ac || ac > 2 || sc > 2 || n->reglen != 4 * (ac + sc))
      return -1;
    ulong base = number(n->reg, ac), span = sc ? number(n->reg + ac * 4, sc) : 0;
    if (base + span < base)
      return -1;
    if (parent->reserved) {
      // The linker and allocator exclude the firmware's first superpage.
      if (base + span > RAM_BASE + (1UL << 21))
        return -1;
    } else if (n->cpu) {
      if (base >= 64 || (mask & (1UL << base)))
        return -1;
      mask |= 1UL << base;
      if (base == boot)
        boot_intc = n->intc;
      else if (board.count < RV_HARTS)
        board.hart[board.count++] = base;
      else
        return -1;
    } else if (n->memory) {
      if (ram_end || base != RAM_BASE || span < (64UL << 20) || span > (1UL << 30) ||
          (span & ((1UL << 21) - 1)))
        return -1;
      ram_end = base + span;
    } else if (n->plic) {
      if (board.plic || (base & ((1UL << 21) - 1)))
        return -1;
      board.plic = base;
      plic_size = span;
      contexts = n->contexts;
      ctxlen = n->ctxlen;
    } else if (n->virtio) {
      if (board.slots == RV_SLOTS || (base & 4095) || span < 4096 ||
          !n->irq || n->irq >= 32)
        return -1;
      board.virtio[board.slots].base = base;
      board.virtio[board.slots++].irq = n->irq;
    }
  }
  return -1;
}
