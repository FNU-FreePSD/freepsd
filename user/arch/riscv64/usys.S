#include "inc/syscall.h"
.text
#define SYSCALL(name) .globl fnu_ ## name; fnu_ ## name: li a7, SYS_ ## name; ecall; ret
#include "inc/syscalls.inc"
