#pragma once
#include <abi/elf.h>

#define ELF_MAX_VALID_PHDR 32

static inline int elf_header_ok(const struct elfhdr *h, uint64_t size) {
  return size >= sizeof(*h) && elf_native(h) && h->phnum &&
         h->phnum <= ELF_MAX_VALID_PHDR && h->phentsize == sizeof(struct proghdr) &&
         h->phoff <= size && h->phnum * sizeof(struct proghdr) <= size - h->phoff;
}

static inline int elf_segment_ok(const struct proghdr *ph, uint64_t size,
                                 uintptr_t base, uintptr_t limit) {
  uintptr_t end = ph->vaddr + ph->memsz;
  return ph->filesz <= ph->memsz && ph->vaddr >= base &&
         end >= ph->vaddr && end <= limit && ph->off <= size &&
         ph->filesz <= size - ph->off;
}
