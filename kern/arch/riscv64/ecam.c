#include "defs.h"
#include "board.h"
#include "pci.h"
#include "ulogfmt.h"
#include "memlayout.h"
#include <machine/cpu.h>

void pci_lock_enable(void) {} // ECAM has no shared index register.
static struct { uint bus, slot; } upstream[256];
static uint last_bus;
static ulong next_bar;
uint32_t pci_msi_address(void) { return board.imsic + (board.imsic ? board.context * 4096 : 0); }

static uintptr_t address(uint b, uint d, uint f, uint off, uint width) {
  if (!board.pci_size || b >= board.ecam_size >> 20 || d >= 32 || f >= 8 ||
      off >= 4096 || (off & (width - 1)))
    return 0;
  return PCI_ALIAS + (b << 20) + (d << 15) + (f << 12) + off;
}

#define ACCESS(bits, type) \
type pci_read##bits(uint b, uint d, uint f, uint off) { \
  uintptr_t a = address(b,d,f,off,sizeof(type)); \
  if (!a) return (type)-1; \
  type v = *(volatile type *)a; \
  __asm__ volatile("fence iorw, iorw" ::: "memory"); \
  return v; \
} \
void pci_write##bits(uint b, uint d, uint f, uint off, type v) { \
  uintptr_t a = address(b,d,f,off,sizeof(type)); \
  if (a) { \
    __asm__ volatile("fence iorw, iorw" ::: "memory"); \
    *(volatile type *)a = v; \
    __asm__ volatile("fence iorw, iorw" ::: "memory"); \
  } \
}
ACCESS(8, uint8_t)
ACCESS(16, uint16_t)
ACCESS(32, uint32_t)

int pci_route_intx(const struct pci_device *p, struct pci_intr *out) {
  uint pin = pci_read8(p->bus, p->device, p->function, PCI_REG_INTERRUPT_PIN);
  if (!pin || pin > 4 || p->bus > last_bus)
    return -1;
  uint bus = p->bus, slot = p->device;
  while (bus) {
    pin = (pin - 1 + slot) % 4 + 1;
    slot = upstream[bus].slot;
    bus = upstream[bus].bus;
  }
  uint irq = board.pci_irq[slot & 3][pin - 1];
  if (!irq)
    return -1;
  out->kind = PCI_INTR_INTX;
  out->irq = out->vector = irq;
  return 0;
}

// Allocate child bus numbers and contiguous 1 MiB bridge windows depth first.
#define GRANULE (1UL << 20)
static int configure_bus(uint bus, uint depth) {
  ulong end = board.pci_mem + board.pci_size;
  for (uint d = 0; d < 32; d++) {
    for (uint f = 0; f < 8; f++) {
      if (pci_read16(bus,d,f,0) == 0xffff)
        continue;
      uint hdr = pci_read8(bus,d,f,PCI_REG_HEADER_TYPE);
      if ((hdr & 127) == 1) {
        if (depth >= 8 || last_bus + 1 >= board.ecam_size >> 20)
          return -1;
        uint child = ++last_bus;
        upstream[child].bus = bus;
        upstream[child].slot = d;
        pci_write16(bus,d,f,PCI_REG_COMMAND,0);
        pci_write32(bus,d,f,0x18,bus | child << 8 | 255 << 16);
        ulong base = next_bar = (next_bar + GRANULE - 1) & ~(GRANULE - 1);
        if (configure_bus(child, depth + 1))
          return -1;
        next_bar = (next_bar + GRANULE - 1) & ~(GRANULE - 1);
        pci_write8(bus,d,f,0x1a,last_bus);
        pci_write32(bus,d,f,0x24,0xfff0);
        pci_write16(bus,d,f,0x1c,0xf0);
        pci_write32(bus,d,f,0x20,(base >> 16) | ((next_bar - 1) & 0xfff00000));
        pci_write16(bus,d,f,PCI_REG_COMMAND,6);
        continue;
      }
      if ((hdr & 127) != 0)
        continue;
      struct pci_device p = {0};
      pci_read_bars(bus,d,f,&p);
      for (uint i = 0; i < 6; i++) {
        ulong n = p.bar_size[i];
        if (!n || p.bar_is_io[i])
          continue;
        if (n > board.pci_size || (n & (n - 1)))
          return -1;
        next_bar = (next_bar + n - 1) & ~(n - 1);
        if (next_bar > end - n)
          return -1;
        uint off = PCI_REG_BAR0 + 4*i;
        uint flags = pci_read32(bus,d,f,off) & 15;
        if ((flags & 6) == 4)
          pci_write32(bus,d,f,off + 4,0);
        pci_write32(bus,d,f,off,next_bar | flags);
        next_bar += n;
      }
      printf("PCI: %u:%u.%u %04x:%04x\n", bus, d, f, pci_read16(bus,d,f,0), pci_read16(bus,d,f,2));
      if (!(hdr & 128))
        break;
    }
  }
  return 0;
}

void platform_attach(void) {
  if (!board.pci_size || !board.ecam_size)
    return;
  next_bar = board.pci_mem;
  if (configure_bus(0, 0)) {
    printf("PCI: insufficient bus numbers or MMIO space\n");
    return;
  }
  driver_attach_pci_devices();
}

// Include BDF, device identity and assigned memory layout in the resume check.
uint32_t rv_pci_identity(uint32_t sum) {
  if (!board.pci_size)
    return sum;
  for (uint b = 0; b <= last_bus; b++)
    for (uint d = 0; d < 32; d++)
      for (uint f = 0; f < 8; f++) {
        uint id = pci_read32(b,d,f,0);
        if ((id & 0xffff) == 0xffff)
          continue;
        uint key[8] = {b << 8 | d << 3 | f, id};
        uint bars = (pci_read8(b,d,f,PCI_REG_HEADER_TYPE) & 127) ? 2 : 6;
        for (uint i = 0; i < bars; i++)
          key[i + 2] = pci_read32(b,d,f,PCI_REG_BAR0 + 4*i);
        sum = ulog_crc(sum, (const uchar *)key, sizeof(key));
      }
  return sum;
}
