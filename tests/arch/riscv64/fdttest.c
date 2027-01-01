// Host test using the same parser as the supervisor kernel.
#include <stdint.h>
#include <stdio.h>
#define USE_STD
#include "board.h"

static unsigned char blob[2 << 20];

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FDT check failed: %s\n", #x); return 1; } } while (0)

int main(void) {
  size_t len = fread(blob, 1, sizeof(blob), stdin);
  CHECK(len >= 40);
  CHECK(rv_fdt(blob, len, 3) == 0);
  CHECK(board.count == 4 && board.hart[0] == 3 && board.slots == 8);
  CHECK(board.context == 7 && board.plic && timebase == 10000000);
  CHECK(ram_end == 0x90000000UL);
  CHECK(board.ecam == 0x30000000UL && board.ecam_size == 0x10000000UL);
  CHECK(board.pci_mem == 0x40000000UL && board.pci_size == 0x40000000UL);
  for (unsigned i = 0; i < 4; i++)
    for (unsigned j = 0; j < 4; j++)
      CHECK(board.pci_irq[i][j] == 32 + (i + j) % 4);
  CHECK(rv_fdt(blob, len, 0) == 0 && board.context == 1);
  CHECK(rv_fdt(blob, len, 4) < 0);
  CHECK(rv_fdt(blob, 39, 0) < 0);
  CHECK(rv_fdt(blob, len - 1, 0) < 0);
  // Corrupt magic, offsets and block lengths independently.
  unsigned fields[] = {0, 4, 8, 12, 16, 32, 36};
  for (unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
    blob[fields[i]] ^= 0x80;
    CHECK(rv_fdt(blob, len, 0) < 0);
    blob[fields[i]] ^= 0x80;
  }
  puts("Device Tree parsing: ok");
  return 0;
}
