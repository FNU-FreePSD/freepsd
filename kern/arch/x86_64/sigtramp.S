#include "inc/syscall.h"

#include <abi/syscall.h>
#define SIGF_SC 24

  .section .rodata
  .globl sigcode
  .align 16
sigcode:
  call *%rax
  leaq SIGF_SC(%rsp), %rdi
  movq $SYS_sigreturn, %rax
  int $T_SYSCALL
  .globl sigcoderet
sigcoderet:
  ud2
  .globl esigcode
esigcode:
