// QEMU virt PLIC, boot hart supervisor context.
#include "board.h"
#define PLIC_ENABLE (0x2000UL + 128 * board.context)
#define PLIC_THRESHOLD (0x200000UL + 4096 * board.context)
#define PLIC_CLAIM (PLIC_THRESHOLD + 4)
#include "defs.h"
#include "memlayout.h"
#include "rv.h"

static void (*handlers[128])(void);
static struct {
  int (*fn)(void *);
  void *arg;
} shared[128][8];

static volatile uint32_t *reg(uint offset) {
  return (volatile uint32_t *)(PLIC_VA + offset);
}

// IMSIC identities 1..63 mirror wired interrupts, 64..127 are PCI MSIs.
static ulong allocated;
int intr_vector_alloc(void) {
  if (!board.imsic || !~allocated)
    return -1;
  int i = __builtin_ctzl(~allocated);
  allocated |= 1UL << i;
  return 64 + i;
}

void intr_vector_free(int v) {
  if (v >= 64 && v < 128)
    allocated &= ~(1UL << (v - 64));
}

static void indirect(uint index, ulong bits) {
  __asm__ volatile("csrw 0x150, %0; csrs 0x151, %1" :: "r"(index), "r"(bits) : "memory");
}

static void enable(uint irq) {
  if (board.imsic) {
    if (irq < 64) {
      *reg(0) = 0x104; // domain enabled, MSI delivery
      *reg(4 * irq) = 6; // level high
      *reg(0x3000 + 4 * irq) = (board.context << 18) | irq;
      *reg(0x1edc) = irq;
    }
    indirect(0xc0 + 2 * (irq / 64), 1UL << (irq % 64));
    indirect(0x70, 1);
    __asm__ volatile("fence iorw, iorw; csrs sie, %0" :: "r"(1UL << 9) : "memory");
    return;
  }

  *reg(4 * irq) = 1;
  *reg(PLIC_THRESHOLD) = 0;
  *reg(PLIC_ENABLE + 4 * (irq / 32)) |= 1U << (irq % 32);
  __asm__ volatile("fence iorw, iorw; csrs sie, %0" :: "r"(1UL << 9) : "memory");
}

void plic_enable(uint irq, void (*handler)(void)) {
  if (!irq || irq >= 32 || handlers[irq])
    panic("invalid PLIC source %u", irq);
  handlers[irq] = handler;
  enable(irq);
}

int intr_establish(int irq, int (*fn)(void *), void *arg, const char *name) {
  (void)name;
  if (irq < 32 || irq >= (board.imsic ? 128 : 64) || !fn)
    return -1;
  for (uint i = 0; i < 8; i++) {
    if (shared[irq][i].fn)
      continue;
    shared[irq][i].arg = arg;
    shared[irq][i].fn = fn;
    enable(irq);
    return irq;
  }
  return -1;
}

void plic_dispatch(void) {
  uint irq;
  if (board.imsic) {
    ulong top;
    __asm__ volatile("csrrw %0, 0x15c, zero" : "=r"(top) :: "memory");
    irq = top >> 16;
  } else
    irq = *reg(PLIC_CLAIM);
  __asm__ volatile("fence iorw, iorw" ::: "memory");
  if (!irq)
    return;
  if (irq >= 128 || (!handlers[irq] && !shared[irq][0].fn))
    panic("unexpected PLIC source %u", irq);
  if (handlers[irq])
    handlers[irq]();
  else
    for (uint i = 0; i < 8 && shared[irq][i].fn; i++)
      shared[irq][i].fn(shared[irq][i].arg);
  __asm__ volatile("fence iorw, iorw" ::: "memory");
  if (!board.imsic)
    *reg(PLIC_CLAIM) = irq;
}
