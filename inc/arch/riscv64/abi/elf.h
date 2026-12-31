#pragma once
#include "inc/elf64.h"

static inline int elf_native(const struct elfhdr *h) {
  /* ELFCLASS64, ELFDATA2LSB, EV_CURRENT, EM_RISCV. */
  return h->magic == ELF_MAGIC && h->elf[0] == 2 && h->elf[1] == 1 &&
         h->elf[2] == 1 && h->machine == 243 && !(h->flags & ~0x7u) && h->version == 1 &&
         h->ehsize == sizeof(*h);
}
