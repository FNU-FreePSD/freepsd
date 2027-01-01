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
int ioapic_gsi_vector(int gsi, int cpu, int level, int low) {
  (void)gsi; (void)cpu; (void)level; (void)low;
  return -1;
}
int ioapic_isa_vector(int irq, int cpu) { (void)irq; (void)cpu; return -1; }
int acpi_idle_key(void) { return 0; }
