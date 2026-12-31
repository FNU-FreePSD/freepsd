/* Arch stubs for common kernel code that has no RISC-V hardware path. */
#include "defs.h"
#include "pci.h"

volatile uint64_t console_said;

void trap_sysctl(void) {}
static int idle_text(void *arg, char *out, size_t max) {
  (void)arg;
  return snprintf(out, max, "wfi");
}
void idle_sysctl(void) { sysctl_add_string_fn("hw.cpu.idle", idle_text, 0, 0); }
void pm_trace_step(int step, int sub) { (void)step; (void)sub; }



/* Interrupt controller: riscv uses PLIC directly. */
void intr_init(void) {}
int intr_establish(int vector, int (*fn)(void *), void *arg, const char *name) {
  (void)fn; (void)arg; (void)name;
  return vector;
}
int intr_vector_alloc(void) { return -1; }
void intr_vector_free(int v) { (void)v; }
int ioapic_gsi_vector(int gsi, int cpu, int level, int low) {
  (void)gsi; (void)cpu; (void)level; (void)low;
  return -1;
}
int ioapic_isa_vector(int irq, int cpu) { (void)irq; (void)cpu; return -1; }
int acpi_idle_key(void) { return 0; }

/* PCI is not implemented on QEMU virt (MMIO VirtIO is used instead). */
void pci_lock_enable(void) {}
uint32_t pci_read32(uint bus, uint dev, uint func, uint offset) {
  (void)bus; (void)dev; (void)func; (void)offset;
  return 0xffffffffu;
}
uint16_t pci_read16(uint bus, uint dev, uint func, uint offset) {
  return (uint16_t)pci_read32(bus, dev, func, offset);
}
uint8_t pci_read8(uint bus, uint dev, uint func, uint offset) {
  return (uint8_t)pci_read32(bus, dev, func, offset);
}
void pci_write32(uint bus, uint dev, uint func, uint offset, uint32_t value) {
  (void)bus; (void)dev; (void)func; (void)offset; (void)value;
}
void pci_write16(uint bus, uint dev, uint func, uint offset, uint16_t value) {
  (void)bus; (void)dev; (void)func; (void)offset; (void)value;
}
void pci_write8(uint bus, uint dev, uint func, uint offset, uint8_t value) {
  (void)bus; (void)dev; (void)func; (void)offset; (void)value;
}
uint32_t pci_msi_address(void) { return 0; }
int pci_route_intx(const struct pci_device *dev, struct pci_intr *out) {
  (void)dev; (void)out;
  return -1;
}
