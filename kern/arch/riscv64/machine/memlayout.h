#pragma once
#include "inc/types.h"
#define RAM_BASE 0x80000000UL
extern uintptr_t ram_end;
#define RAM_END ram_end
#define DMAP_BASE RAM_BASE
#define KERNBASE RAM_BASE
#define KERNLINK 0x80200000UL
#define KHEAP_BASE 0xc0000000UL
#define KHEAP_SIZE 0x10000000UL
#define USERBASE 0x400000UL
#define MMAPBASE 0x10000000UL
#define USERTOP 0x40000000UL
#define SIGCODE_VA (USERTOP - 8192)
#define USRSTACK SIGCODE_VA
#define P2V(a) ((void *)(uintptr_t)(a))
#define V2P(a) ((uintptr_t)(a))
#define BOOT_MAP_LIMIT RAM_END
// QEMU virt MMIO sits below USERTOP. Use a supervisor-only alias.
#define PCI_ALIAS 0x100000000UL
#define VIRTIO_VA 0x40001000UL
#define PLIC_VA 0x40400000UL
uint32_t rv_hibernate_id(void);
#define HIB_PLATFORM_ID rv_hibernate_id
uint64_t rv_resume_cookie(void);
#define HIB_RESUME_COOKIE rv_resume_cookie
