#include "callout.h"
#include "uvm.h"
#include "blockdev.h"
#include "defs.h"
#include "inc/bootinfo.h"
#include "inc/product.h"
#include "malloc.h"
#include "net/if.h"
#include "platform.h"
#include "sched.h"
#include "task.h"
#include "ufs2.h"

void kmain(struct fnu_bootinfo *bi) {
  platform_bootstrap(bi);
  wsmouseinit();
  uaudioinit();
  vfs_init();
  devfs_init();
  platform_cpu_init();
  contig_lock_enable();
  pci_lock_enable();
  kmeminit();
  kheap_init();
  sysctl_init();
  init_param2();
  sched_init();
  param_sysctl();
  shutdown_sysctl();
  trap_sysctl();
  idle_sysctl();
  kernel_text_sysctl();
  callout_startup();
  socketinit();
  platform_intr_init();
  console_enable_input();
  msgbuf_init();
  platform_console_intr();
  bootinfo_print();
  platform_report();
  randominit();
  randomdevinit();
  uvminit();
  futex_init();
  memdevinit();
  hotpluginit();
  sysmouseinit();
  partition_init();
  net_init();
  printf("%s %s\n%s\n%s\n", FNU_PRODUCT_NAME, FNU_PRODUCT_VERSION,
          FNU_PRODUCT_VENDOR, FNU_PRODUCT_EXPANSION);
  pinit();
  fileinit();
  pipeinit();
  eventinit();
  fifoinit();
  ufs2_init();
  ramdisk_init();
  platform_start_cpus();
  page_init_rest(); // secondary CPUs now have stacks
  binit();
  blockdev_stage_init();
  framebuffer_shadow_init();
  platform_devices();
  driver_framework_init();
  e1000_driver_init();
  ix_driver_init();
  vmx_driver_init();
  virtio_net_driver_init();
  re_driver_init();
  platform_storage_init();
  ahci_driver_init();
  nvme_driver_init();
  virtio_gpu_driver_init();
  usbd_init();
  uhub_init();
  hid_init();
  ukbd_init();
  ums_init();
  umass_init();
  urndis_init();
  uaudio_init();
  xhci_driver_init();
  ehci_driver_init();
  platform_attach();
  create_init();
  softclock_start();
  taskq_start();
  netisr_start();
  platform_threads();
  kthread_create(console_refresh_thread, 0, 0, "consrefresh");
  kthread_create(usbd_explore_thread, 0, 0, "usbexplore");
  kthread_create(bio_syncer, 0, 0, "syncer");
  kthread_create(ufs2_logger, 0, 0, "ufs2log");
  kthread_create(pagedaemon, 0, 0, "pagedaemon");
  kthread_create(kheap_reclaimer, 0, 0, "kheap");
  platform_run();
}
