#ifndef _MACHINE_FPU_H_
#define _MACHINE_FPU_H_

#include <sys/types.h>

/* User-visible floating point state: f0-f31 and fcsr. */
struct savefpu {
  uint64_t f[32];
  uint32_t fcsr;
  uint32_t pad;
};

#endif /* _MACHINE_FPU_H_ */
