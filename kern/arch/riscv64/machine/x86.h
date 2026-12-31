#pragma once
/* RISC-V has no x86 I/O ports; drivers that probe PCI port I/O see nothing. */
#include "inc/types.h"

static inline uint8_t inb(ushort port) { (void)port; return 0xff; }
static inline uint16_t inw(ushort port) { (void)port; return 0xffff; }
static inline uint32_t inl(ushort port) { (void)port; return 0xffffffffu; }
static inline void outb(ushort port, uint8_t v) { (void)port; (void)v; }
static inline void outw(ushort port, uint16_t v) { (void)port; (void)v; }
static inline void outl(ushort port, uint32_t v) { (void)port; (void)v; }
