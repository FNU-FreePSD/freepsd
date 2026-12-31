#ifndef FREEPSD_ABI_SIGCONTEXT_H
#define FREEPSD_ABI_SIGCONTEXT_H

#include "inc/types.h"

struct fnu_sigcontext {
  uint64_t rax, rbx, rcx, rdx, rbp, rsi, rdi;
  uint64_t r8, r9, r10, r11, r12, r13, r14, r15;
  uint64_t trapno;
  uint64_t err;
  uint64_t rip;
  uint16_t cs;
  uint16_t cs_pad1;
  uint32_t cs_pad2;
  uint64_t rflags;
  uint64_t rsp;
  uint16_t ss;
  uint16_t ss_pad1;
  uint32_t ss_pad2;
  uint64_t mask;
  int32_t sig;
  int32_t pad;
  uint64_t cookie;
  uint64_t fpstate;
};

#define FNU_FPSTATE_SIZE 512

#endif
