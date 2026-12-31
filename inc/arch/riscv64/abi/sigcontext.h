#pragma once
#include <abi/ptrace.h>

struct fnu_sigcontext {
  struct fnu_regs regs;
  uint64_t mask, cookie;
  uint64_t fpstate;
};

#define FNU_FPSTATE_SIZE (32 * 8 + 8)
