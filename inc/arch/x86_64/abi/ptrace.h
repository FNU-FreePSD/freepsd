#ifndef FREEPSD_ABI_PTRACE_H
#define FREEPSD_ABI_PTRACE_H

#include "inc/types.h"

#define FNU_PT_STEP (FNU_PT_FIRSTMACH + 0)
#define FNU_PT_GETREGS (FNU_PT_FIRSTMACH + 1)
#define FNU_PT_SETREGS (FNU_PT_FIRSTMACH + 2)
#define FNU_PT_GETFPREGS (FNU_PT_FIRSTMACH + 3)
#define FNU_PT_SETFPREGS (FNU_PT_FIRSTMACH + 4)
#define FNU_PT_GETDBREGS (FNU_PT_FIRSTMACH + 5)
#define FNU_PT_SETDBREGS (FNU_PT_FIRSTMACH + 6)

struct fnu_dbregs {
  uint64_t dr[8];
};

struct fnu_fpregs {
  uint8_t image[512];
};

struct fnu_regs {
  uint64_t rax, rbx, rcx, rdx, rbp, rsi, rdi;
  uint64_t r8, r9, r10, r11, r12, r13, r14, r15;
  uint64_t rip, rflags, rsp;
  uint64_t cs, ss;
};

#endif
