#include "net/if.h"
#include "board.h"
#include "defs.h"
#include "inc/stat.h"
#include "proc.h"
#include "memlayout.h"
#include "inc/product.h"
#include "inc/bootinfo.h"
#include "inc/abi.h"
#include "inc/signal.h"
#include "callout.h"
#include "blockdev.h"
#include "ufs2.h"
#include "sched.h"
#include "task.h"
#include "vfs.h"
#include "malloc.h"
#include "kclock.h"
#include "platform.h"
#include "platform_console.h"
#include <machine/cpu.h>
#include "rv.h"

extern char root_start[], root_end[], end[];
extern struct cpu_info cpus[];
extern void kmain(struct fnu_bootinfo *);

static struct fnu_bootinfo bi;

static long sbi(long id, ulong arg) {
  register long a0 __asm__("a0") = arg;
  register long a1 __asm__("a1") = 0;
  register long a7 __asm__("a7") = id;
  __asm__ volatile("ecall" : "+r"(a0), "+r"(a1) : "r"(a7) : "memory");
  return a0;
}

static long sbi_ext(ulong eid, ulong fid, ulong a0v, ulong a1v) {
  register long a0 __asm__("a0") = (long)a0v;
  register long a1 __asm__("a1") = (long)a1v;
  register long a6 __asm__("a6") = (long)fid;
  register long a7 __asm__("a7") = (long)eid;
  __asm__ volatile("ecall" : "+r"(a0), "+r"(a1) :
                   "r"(a6), "r"(a7) : "memory");
  return a0;
}

void timer_arm(void) { sbi(0, cpu_counter() + TIMEBASE / HZ); }

void delay_init(void) {}
void delay(uint us) {
  uint64_t hz = cpu_counter_hz();
  uint64_t n = hz ? (uint64_t)us * hz / 1000000 : (uint64_t)us * 100;
  uint64_t start = cpu_counter();
  while (cpu_counter() - start < n)
    cpu_relax();
}
void delay_ms(uint ms) { while (ms--) delay(1000); }

int rtc_read(struct fnu_rtctime *t) { (void)t; return -1; }
void rtc_write(int64_t secs) { (void)secs; }
void rtc_raw_regs(uint8 *regs) { (void)regs; }
void rtc_raw(uint8 *raw) { (void)raw; }
int rtc_decode(const uint8 *raw, struct fnu_rtctime *t) { (void)raw; (void)t; return -1; }
void rtc_image(int64_t secs, uint8 *p) { (void)secs; (void)p; }

int sys_hwinfo(struct proc *p, const register_t *uap, register_t *retval __unused) {
  struct fnu_hwinfo hw;
  hwinfo_fill(&hw);
  if (copyout(p->p_p->pgdir, (uintptr_t)uap[0], &hw, sizeof(hw)) < 0)
    return FNU_ERR_FAULT;
  return 0;
}

int sys_diskinfo(struct proc *p, const register_t *uap, register_t *retval) {
  struct fnu_diskinfo e;
  uint64_t dst = uap[0];
  int capacity = (int)uap[1], n = 0, i;
  if (capacity < 0)
    return FNU_ERR_INVALID;
  for (i = 0;; i++) {
    uint dev;
    if (blockdev_nth_disk((uint)i, &dev) < 0)
      break;
    if (blockdev_ident(dev, &e) < 0)
      continue;
    if (n < capacity &&
        copyout(p->p_p->pgdir, (uintptr_t)(dst + n * sizeof(e)), &e, sizeof(e)) < 0)
      return FNU_ERR_FAULT;
    n++;
  }
  *retval = capacity == 0 || n < capacity ? n : capacity;
  return 0;
}

void hwinfo_fill(struct fnu_hwinfo *hw) {
  memset(hw, 0, sizeof(*hw));
  strlcpy(hw->cpu_brand, "RISC-V virt", sizeof(hw->cpu_brand));
  strlcpy(hw->cpu_vendor, "QEMU", sizeof(hw->cpu_vendor));
  hw->cpu_count = ncpus;
  hw->ram_total = get_total_ram();
  hw->ram_free = get_free_ram();
}

/* ---- console / SBI serial ---- */

void uartintr_enable(void) {}
void uart_announce(void) { printf("ttyu0: SBI console\n"); }
int uart_ports(void) { return 1; }
int uart_console_speed(void) { return 115200; }
void comcnputc(int c) { sbi(1, (ulong)(uchar)c); }
int comcncheckc(void) {
  long c = sbi(2, 0);
  return c < 0 ? -1 : (int)(c & 0xff);
}
int cncheckc(void) { return comcncheckc(); }

void uart_tty_putc(int unit, int c) {
  (void)unit;
  sbi(1, (ulong)(uchar)c);
}
int uart_tx_full(int unit) { (void)unit; return 0; }
int uart_outq(int unit) { (void)unit; return 0; }
static int uart_tx_chan_dummy;
void *uart_tx_chan(int unit) { (void)unit; return &uart_tx_chan_dummy; }
void uart_drain(int unit) { (void)unit; }
int uart_param(int unit, const struct fnu_ttymode *t) { (void)unit; (void)t; return 0; }
int uart_ioctl(int unit, uint64_t cmd, int *val) {
  (void)unit;
  if (cmd == FNU_TTYGETLINES && val)
    *val = 0;
  return 0;
}

void platform_text_show(const vtcell_t *cells, int n) { (void)cells; (void)n; }
void platform_text_cursor(int pos) { (void)pos; }
void platform_input_init(void) {}
int platform_idle_key(void) { return 0; }
int platform_cpu_id(void) {
  struct cpu_info *c = curcpu();
  return c != 0 ? (int)(c - cpus) : 0;
}
void platform_stop_cpus(void) {}
void platform_backtrace(void *frame) {
  uintptr_t *fp = frame;
  int i;
  for (i = 0; i < 12 && fp != 0 && ((uintptr_t)fp & 7) == 0; i++) {
    uintptr_t ra = fp[-1];
    if (ra == 0 || ra > 0xffffffffUL)
      break;
    printf("  [%d] 0x%lx\n", i, (ulong)ra);
    {
      uintptr_t next = fp[-2];
      if (next <= (uintptr_t)fp)
        break;
      fp = (uintptr_t *)next;
    }
  }
}

/* ---- input thread ---- */

static void sbi_input(void *arg) {
  (void)arg;
  for (;;) {
    int n = 0;
    long c;
    while ((c = sbi(2, 0)) >= 0) {
      int ch = (int)(c & 0xff);
      console_serial_input(0, &ch, 1);
      if (++n >= 32)
        break;
    }
    if (n == 0)
      tsleep(&sbi_input, PUSER, "sbiin", 1);
  }
}

/* ---- shutdown ---- */

void machine_restart(void) {
  cpu_intr_disable();
  sbi_ext(0x53525354UL, 0, 1, 0);
  sbi(8, 0);
  for (;;)
    cpu_halt();
}

void system_halt(int howto) {
  uint64_t s = ticks / HZ;
  int how = howto & 0xff;
  cpu_intr_disable();
  printf("Uptime: %dd %dh %dm %ds\n", (int)(s / 86400), (int)(s % 86400 / 3600),
         (int)(s % 3600 / 60), (int)(s % 60));
  if (panicstr == 0) {
    vfs_sync();
    msgbuf_dump(0);
    vfs_dismount_all();
    blockdev_flush_all();
    if (how != FNU_HALT_REBOOT)
      blockdev_powerdown_all();
    driver_shutdown_all();
  }
  if (how == FNU_HALT_REBOOT) {
    printf("Rebooting...\n");
    machine_restart();
  }
  printf("Powering system off\n");
  if (how == FNU_HALT_POWEROFF)
    rv_poweroff();
  sbi(8, 0);
  for (;;)
    cpu_halt();
}

void rv_poweroff(void) {
  sbi_ext(0x53525354UL, 0, 0, 0);
  sbi(8, 0);
  for (;;)
    cpu_halt();
}

static int panic_reboot_wait_time = 15;
void shutdown_sysctl(void) {
  rv_hibernate_init();
  int n;
  if (getenv_int("kern.panic_reboot_wait_time", &n) && n >= -1)
    panic_reboot_wait_time = n;
  sysctl_add_int("kern.panic_reboot_wait_time", &panic_reboot_wait_time,
                 FNU_CTLF_STDIO | FNU_CTLF_WRITE, -1, 1 << 30);
}
void shutdown_panic(void) { (void)panic_reboot_wait_time; }

/* ---- platform API ---- */

void platform_bootstrap(struct fnu_bootinfo *info) {
  fpuinit();
  bootinfo_init(V2P(info));
  page_init(end);
  hat_kern_setup();
  kernel_text_init();
  msgbuf_attach(msgbuf_reserved());
  contig_setup();
}

void platform_cpu_init(void) {
  uptime_init();
  clockinit();
  delay_init();
  consoleinit();
}

void platform_intr_init(void) {}
void platform_report(void) {}
void platform_start_cpus(void) { rv_start_harts(); }
void platform_devices(void) {}
void platform_threads(void) {
  kthread_create(sbi_input, 0, 0, "sbiinput");
}
int platform_pm_trace(void) { return 0; }
void platform_suspend_timer(void) { rv_io_stop(); }
void platform_console_intr(void) {
  uartintr_enable();
  uart_announce();
}
extern char rv_installer[] __attribute__((weak));

void platform_storage_init(void) {
  rv_net_init();
  rv_gpu_init();
  rv_input_init();
  if ((bi.modules == 0 || rv_installer) && virtio_blk_init() < 0)
    panic("no usable writable VirtIO block device");
}
void platform_run(void) {
  __asm__ volatile("csrs sie, %0" :: "r"(34UL));
  timer_arm();
  rv_release_harts();
  scheduler();
}

void rv_boot(ulong hart, const void *dtb) {
  __asm__ volatile("csrw sscratch, zero; csrw stvec, %0" :: "r"(rv_trap));
  printf("%s riscv64 / QEMU virt\n", FNU_PRODUCT_NAME);
  if (rv_fdt(dtb, 2UL << 20, hart))
    panic("invalid or unsupported QEMU virt Device Tree");
  ncpus = board.count;
  printf("FDT: boot hart %lu, %d harts, %lu MiB, %lu Hz, %u VirtIO slots\n",
         hart, ncpus, (ram_end - RAM_BASE) >> 20, timebase, board.slots);
  memset(&bi, 0, sizeof(bi));
  bi.magic = FNU_BOOTINFO_MAGIC;
  bi.version = FNU_BOOTINFO_VERSION;
  bi.size = sizeof(bi);
  bi.memranges = 1;
  bi.mem[0].base = RAM_BASE + (1UL << 21);
  bi.mem[0].length = RAM_END - bi.mem[0].base;
  bi.mem[0].type = FNU_MEM_RAM;
  bi.console = FNU_CONSOLE_NONE;
  uintptr_t image_size = V2P(root_end) - V2P(root_start);
  if (image_size == 0) {
    strlcpy(bi.env, "vfs.root.mountfrom=ufs2:vd0;ufs2:part-by-label/fnu-root", sizeof(bi.env));
  } else {
    bi.modules = 1;
    bi.module[0].base = V2P(root_start);
    bi.module[0].size = image_size;
    strlcpy(bi.module[0].name, "ramdisk", sizeof(bi.module[0].name));
    static const char live[] = "boot_ramdisk=YES\0boot_install=YES";
    memcpy(bi.env, live, rv_installer ? sizeof(live) : sizeof("boot_ramdisk=YES"));
  }
  kmain(&bi);
  for (;;)
    cpu_halt();
}
