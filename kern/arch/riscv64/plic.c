// QEMU virt PLIC, boot hart supervisor context.
#include "board.h"
#define PLIC_ENABLE (0x2000UL + 128 * board.context)
#define PLIC_THRESHOLD (0x200000UL + 4096 * board.context)
#define PLIC_CLAIM (PLIC_THRESHOLD + 4)
#include "defs.h"
#include "memlayout.h"
#include "rv.h"

static void (*handlers[32])(void);

static volatile uint32_t *reg(uint offset) {
  return (volatile uint32_t *)(PLIC_VA + offset);
}

void plic_enable(uint irq, void (*handler)(void)) {
  if (!irq || irq >= 32 || handlers[irq])
    panic("invalid PLIC source %u", irq);
  handlers[irq] = handler;
  *reg(4 * irq) = 1;
  *reg(PLIC_THRESHOLD) = 0;
  *reg(PLIC_ENABLE) |= 1U << irq;
  __asm__ volatile("fence iorw, iorw; csrs sie, %0" :: "r"(1UL << 9) : "memory");
}

void plic_dispatch(void) {
  uint irq = *reg(PLIC_CLAIM);
  __asm__ volatile("fence iorw, iorw" ::: "memory");
  if (!irq)
    return;
  if (irq >= 32 || !handlers[irq])
    panic("unexpected PLIC source %u", irq);
  handlers[irq]();
  __asm__ volatile("fence iorw, iorw" ::: "memory");
  *reg(PLIC_CLAIM) = irq;
}
