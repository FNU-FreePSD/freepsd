#ifndef FREEPSD_RISCV64_FPU_H
#define FREEPSD_RISCV64_FPU_H

#include "inc/types.h"

struct savefpu {
  uint64_t f[32];
  uint32_t fcsr;
  uint32_t pad;
};

void fpuinit(void);
void fpusave(struct savefpu *area);
void fpurestore(const struct savefpu *area);
void fpureset(struct savefpu *area);
void fpuclean(struct savefpu *area);
void fpuclear(void);

#endif
