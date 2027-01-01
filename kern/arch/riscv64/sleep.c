#include "board.h"
#include "vio.h"
#include "defs.h"
#include "memlayout.h"
#include "proc.h"
#include "blockdev.h"
#include "hibernate.h"
#include "kclock.h"
#include "vfs.h"
#include "pci.h"
#include "driver.h"
#include "usbdi.h"
#include "ulogfmt.h"
#include "rv.h"
#include "inc/abi.h"

void clock_suspend(void);
void clock_resume(void);

// The unpacker runs in Bare mode with interrupts disabled. All physical
// addresses it touches (including its stack) are accessible directly.
uint64_t hat_resume_pages(uint64_t pages) { (void)pages; return 0; }
uint64_t hat_resume_setup(uint64_t base, uint64_t pages) {
  (void)base;
  (void)pages;
  return 0;
}
uchar *hat_resume_addr(uint64_t pa) { return P2V(pa); }

uint32_t rv_hibernate_id(void) {
  // Reject devices whose DMA queues cannot yet be reconstructed on wake.
  uint disks = 0, nics = 0, gpus = 0, inputs = 0;
  // OpenSBI may choose a different boot hart on the next launch.
  struct rv_board topology = board;
  topology.context = 0;
  for (uint i = 1; i < topology.count; i++) {
    ulong hart = topology.hart[i];
    uint j = i;
    while (j && topology.hart[j - 1] > hart) {
      topology.hart[j] = topology.hart[j - 1];
      j--;
    }
    topology.hart[j] = hart;
  }
  uint32_t crc = ulog_crc(0, (const uchar *)&topology, sizeof(topology));
  crc = ulog_crc(crc, (const uchar *)&timebase, sizeof(timebase));
  for (uint i = 0; i < board.slots; i++) {
    struct vio dev = {.regs = (void *)(VIRTIO_VA + i * PGSIZE)};
    uint id = vio_read(&dev, 8);
    crc = ulog_crc(crc, (const uchar *)&id, sizeof(id));
    switch (id) {
    case 0: break;
    case 1: {
      nics++;
      uchar mac[6];
      for (uint j = 0; j < sizeof(mac); j++)
        mac[j] = ((volatile uchar *)dev.regs)[0x100 + j];
      crc = ulog_crc(crc, mac, sizeof(mac));
      break;
    }
    case 2: disks++; break;
    case 16: gpus++; break;
    case 18: inputs++; break;
    default: return 0;
    }
  }
  if (disks != 1 || nics > 1 || gpus > 1 || inputs > 2)
    return 0;
  return rv_pci_identity(crc) | 1;
}

// No device may DMA into a page while it is being saved or restored.
// The synchronous block queue stays available to the image writer.
void rv_io_stop(void) {
  rv_wait_parked();
  for (uint i = 0; i < board.slots; i++) {
    struct vio dev = {.regs = (void *)(VIRTIO_VA + i * PGSIZE)};
    uint id = vio_read(&dev, 8);
    if (!id || id == 2)
      continue;
    vio_write(&dev, 0x70, 0);
    ulong start = cpu_counter();
    while (vio_read(&dev, 0x70))
      if (cpu_counter() - start > timebase)
        panic("hibernate: VirtIO reset timeout");
  }
}

uint64_t rv_resume_cookie(void) {
  return ((uint64_t)board.context << 8) | (board.hart[0] + 1);
}

static void bind_boot_hart(uint64_t cookie) {
  ulong boot = (cookie & 255) - 1;
  for (uint i = 0; i < board.count; i++) {
    if (board.hart[i] == boot) {
      board.hart[i] = board.hart[0];
      board.hart[0] = boot;
      board.context = cookie >> 8;
      return;
    }
  }
  panic("hibernate: unknown boot hart");
}

extern uint64_t rv_savecpu(void) __attribute__((returns_twice));
static int request, busy;

static int suspend(void *arg, int old) {
  int state = request, result = FNU_ERR_BUSY;
  (void)arg;
  (void)old;
  request = 0;
  if (state != 4 || !rv_hibernate_id())
    return FNU_ERR_UNSUPPORTED;
  if (busy)
    return FNU_ERR_BUSY;
  busy = 1;
  if (hibernate_prepare() < 0) {
    result = FNU_ERR_NOSPACE;
    goto done;
  }
  if (proc_freeze_all() < 0)
    goto release;
  if (hibernate_reserve() < 0) {
    result = FNU_ERR_NOMEMORY;
    goto thaw;
  }
  sched_peg_curproc(&cpus[0]);
  vfs_sync();
  blockdev_stall();
  usbd_suspend();
  if (driver_suspend_all()) {
    usbd_resume(0);
    goto restart;
  }
  pci_suspend();
  cpu_park_others();
  spinlock_enter();
  rv_io_stop();
  clock_suspend();
  uint64_t woke = rv_savecpu();
  int error = 0;
  if (woke) {
    bind_boot_hart(woke);
    hibernate_resumed();
    rv_disk_resume();
  } else {
    error = hibernate_suspend();
  }
  rv_input_resume();
  rv_net_resume();
  rv_gpu_resume();
  rv_start_harts();
  clock_resume();
  timer_arm();
  spinlock_exit();
  pci_resume();
  rv_release_harts();
  driver_resume_all();
  usbd_resume(woke != 0);
  if (woke) {
    printf("hibernate: restored RISC-V context\n");
    result = 0;
  } else {
    if (!error) {
      hibernate_made();
      if (hibernate_write() == 0)
        rv_poweroff();
      error = HIB_WRITE;
    }
    hibernate_explain(error);
    result = FNU_ERR_IO;
  }
restart:
  blockdev_restart();
  sched_unpeg_curproc();
thaw:
  proc_thaw_all();
release:
  hibernate_unprepare();
done:
  busy = 0;
  return result;
}

void rv_hibernate_init(void) {
  sysctl_add_int("hw.acpi.sleep", &request, FNU_CTLF_WRITE, 0, 5);
  sysctl_on_write("hw.acpi.sleep", suspend, 0);
}
