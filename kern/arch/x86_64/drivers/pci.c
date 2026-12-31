#include "pci.h"
#include "acpi.h"
#include "defs.h"
#include "proc.h"
#include "x86.h"

#define PCI_CONFIG_ADDRESS 0x0cf8
#define PCI_CONFIG_DATA    0x0cfc

static struct mutex pci_cfg = MUTEX_INITIALIZER("pci");
static int cfg_locking;

void pci_lock_enable(void) { cfg_locking = 1; }

static void cfg_lock(void) {
  if (cfg_locking)
    mtx_enter(&pci_cfg);
}

static void cfg_unlock(void) {
  if (cfg_locking)
    mtx_leave(&pci_cfg);
}

#define CFG_ADDR(bus, dev, func, offset)                                       \
  (0x80000000U | ((bus) << 16) | ((dev) << 11) | ((func) << 8) |               \
   ((offset) & 0xfc))

uint32_t pci_read32(uint bus, uint dev, uint func, uint offset) {
  uint32_t v;

  cfg_lock();
  outl(PCI_CONFIG_ADDRESS, CFG_ADDR(bus, dev, func, offset));
  v = inl(PCI_CONFIG_DATA);
  cfg_unlock();
  return v;
}

uint16_t pci_read16(uint bus, uint dev, uint func, uint offset) {
  uint16_t v;

  cfg_lock();
  outl(PCI_CONFIG_ADDRESS, CFG_ADDR(bus, dev, func, offset));
  v = inw(PCI_CONFIG_DATA + (offset & 2));
  cfg_unlock();
  return v;
}

uint8_t pci_read8(uint bus, uint dev, uint func, uint offset) {
  uint8_t v;

  cfg_lock();
  outl(PCI_CONFIG_ADDRESS, CFG_ADDR(bus, dev, func, offset));
  v = inb(PCI_CONFIG_DATA + (offset & 3));
  cfg_unlock();
  return v;
}

void pci_write32(uint bus, uint dev, uint func, uint offset, uint32_t value) {
  cfg_lock();
  outl(PCI_CONFIG_ADDRESS, CFG_ADDR(bus, dev, func, offset));
  outl(PCI_CONFIG_DATA, value);
  cfg_unlock();
}

void pci_write16(uint bus, uint dev, uint func, uint offset, uint16_t value) {
  cfg_lock();
  outl(PCI_CONFIG_ADDRESS, CFG_ADDR(bus, dev, func, offset));
  outw(PCI_CONFIG_DATA + (offset & 2), value);
  cfg_unlock();
}

void pci_write8(uint bus, uint dev, uint func, uint offset, uint8_t value) {
  cfg_lock();
  outl(PCI_CONFIG_ADDRESS, CFG_ADDR(bus, dev, func, offset));
  outb(PCI_CONFIG_DATA + (offset & 3), value);
  cfg_unlock();
}

#define MSI_ADDR_BASE 0xfee00000u

uint32_t pci_msi_address(void) {
  return MSI_ADDR_BASE | ((cpus[0].apicid & 0xff) << 12);
}

int pci_route_intx(const struct pci_device *dev, struct pci_intr *out) {
  int pin = pci_read8(dev->bus, dev->device, dev->function, PCI_REG_INTERRUPT_PIN);
  int intin, level = 1, low = 1;
  if (pin >= 1 && pin <= 4 &&
      acpi_pci_route(dev->bus, dev->device, pin - 1, &intin, &level, &low) == 0)
    out->irq = intin;
  else if (pin >= 1 && pin <= 4 &&
           mp_pci_route(dev->bus, dev->device, pin - 1, &intin, &level, &low) == 0)
    out->irq = intin;
  else if (dev->irq != 0 && dev->irq < 16)
    out->irq = dev->irq;
  else
    return -1;
  if ((out->vector = ioapic_gsi_vector(out->irq, 0, level, low)) < 0)
    return -1;
  return 0;
}
