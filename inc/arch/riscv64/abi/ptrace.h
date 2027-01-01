#pragma once
#include "inc/types.h"

struct fnu_regs {
  uint64_t x[32], pc;
};

#define FNU_PT_SOFTSTEP 1
// One-shot user trigger: dr[0] address, dr[1] access mask, dr[2] hit mask.
#define FNU_DB_LOAD 1
#define FNU_DB_STORE 2
#define FNU_DB_EXEC 4
#define FNU_PT_PC_ALIGN 2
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
  uint8_t image[32 * 8 + 8];
};
