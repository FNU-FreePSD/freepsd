#include "acpi.h"
#include "blockdev.h"
#include "defs.h"
#include "malloc.h"
#include "inc/bootinfo.h"
#include "inc/product.h"
#include "memlayout.h"
#include "param.h"
#include "sched.h"
#include "task.h"
#include "mmu.h"
#include "net/if.h"
#include "realmode.h"
#include "ufs2.h"
#include "proc.h"
#include "x86.h"

#include "platform.h"
#include "platform_console.h"

extern char end[];

void platform_bootstrap(struct fnu_bootinfo *bi) {
  com_init();
  i8259_init();
  bootinfo_init((uint64_t)(uintptr_t)bi);
  page_init(end);
  nxinit();
  hat_kern_setup();
  page_boot_tables_free();
  kernel_text_init();
  lowmem_init();
  msgbuf_attach(msgbuf_reserved());
  contig_setup();
}

void platform_cpu_init(void) {
  realmode_init();
  framebuffer_init();
  consoleinit();
  delay_init();
  uptime_init();
  efirt_init();
  acpi_init();
  clockinit();
  mpinit();
  lapicinit();
  percpu_attach();
  gdt_init();
  tvinit();
  idtinit();
  lapic_esr_check("the local APIC set up");
  lockup_start();
}

void platform_intr_init(void) {
  smbios_init();
  smbios_sysctl();
  intr_init();
  ioapicinit();
  lapic_esr_check("the I/O APICs");
}

void platform_report(void) {
  acpi_print_summary();
  mtrr_check_ram();
  if (!lapic_timer_hz())
    printf("CLOCK: apic timer would not calibrate, tick is a guess\n");
  efirt_report();
  mcheck_report_boot();
  if (framebuffer_available()) {
    printf("VIDEO: framebuffer %dx%d at 0x%lx, size from %s, modeset %s, back from sleep %s\n",
            framebuffer_width(), framebuffer_height(), framebuffer_phys(),
            framebuffer_mode_source(),
            display_can_modeset() ? "available" : "fixed by firmware", display_resume_how());
    printf("VIDEO: console %d x %d cells, %s\n", framebuffer_columns(),
            framebuffer_rows(), framebuffer_font_name());
  } else
    printf("VIDEO: VBE framebuffer unavailable (reason %d, LFB "
            "0x%lx, %dx%dx%d pitch %d); using VGA text mode\n",
            framebuffer_initialization_error(),
            framebuffer_boot_physical_base(), framebuffer_boot_width(),
            framebuffer_boot_height(), framebuffer_boot_bits_per_pixel(),
            framebuffer_boot_pitch());
}

void platform_start_cpus(void) {
  startothers();
  lapic_esr_check("starting the other cpus");
}

void platform_devices(void) {
  acpi_start();
  lapic_esr_check("acpi");
  psminit();
}

void platform_attach(void) {
  dmar_init();
  driver_attach_pci_devices();
  pm_trace_name_driver();
}

void platform_threads(void) {
  acpi_thread_start();
}

int platform_pm_trace(void) { return acpi_pm_trace_on(); }

void platform_suspend_timer(void) { lapic_suspend(); }

void platform_console_intr(void) {
  uartintr_enable();
  uart_announce();
}

void platform_storage_init(void) { pciide_driver_init(); }

void platform_run(void) {
  lapic_esr_check("the drivers");
  lockup_stop();
  lapic_esr_check("the lockup watch");
  mp_startup_common();
}

// every cpu comes through here
void mp_startup_common(void) {
  nxinit();
  idtinit();
  fpuinit();
  curcpu()->pcputicks = ticks;
  xchg(&(curcpu()->started), 1);
  scheduler();
}

int platform_cpu_id(void) { return lapicid(); }
void platform_stop_cpus(void) { lapic_halt_others(); }

void platform_backtrace(void *frame) {
  uint64_t *rbp = frame;
  int i;

  for (i = 0; i < 12 && ((uintptr_t)rbp >> 63) != 0; i++) {
    printf("  [%d] 0x%lx\n", i, rbp[1]);
    rbp = (uint64_t *)rbp[0];
  }
}
