#include "atkbdcreg.h"
#include "defs.h"
#include "kbdreg.h"
#include "memlayout.h"
#include "platform_console.h"
#include "trap.h"
#include "x86.h"

#define CRTPORT 0x3d4

static ushort *vga = (ushort *)P2V(0xb8000);

void platform_text_show(const vtcell_t *cells, int n) {
  int i;

  for (i = 0; i < n; i++)
    vga[i] = (ushort)(cp437_of(CELL_CP(cells[i])) |
                      ((ushort)CELL_ATTR(cells[i]) << 8));
}

void platform_text_cursor(int pos) {
  outb(CRTPORT, 14);
  outb(CRTPORT + 1, pos >> 8);
  outb(CRTPORT, 15);
  outb(CRTPORT + 1, pos);
}

// cncheckc: polled, at panic
int cncheckc(void) {
  int c;

  if ((c = comcncheckc()) >= 0)
    return c;
  if ((c = atkbd_cncheckc()) >= 0)
    return c;
  return ukbd_cncheckc();
}

// kbd_lock held; not while a thread owns the controller
void kbdc_intr_locked(void) {
  if (kbdc_busy(atkbdc_open()))
    return;
  atkbd_intr_locked();
  psm_intr_locked();
}

static int kbd_irq(void *arg __unused) {
  mtx_enter(&kbd_lock);
  kbdc_intr_locked();
  mtx_leave(&kbd_lock);
  return 1;
}

void platform_input_init(void) {
  atkbdinit();
  intr_establish(ioapic_isa_vector(IRQ_KBD, 0), kbd_irq, (void *)0, "atkbd");
  intr_establish(ioapic_isa_vector(IRQ_AUX, 0), kbd_irq, (void *)0, "atkbd");
}

int platform_idle_key(void) { return acpi_idle_key(); }
