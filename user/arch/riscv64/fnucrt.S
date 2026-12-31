.section .text.start,"ax"
.globl _start
_start:
  # exec leaves a fake return address, then argc, argv and envp on the stack.
  ld a0, 8(sp)
  ld a1, 16(sp)
  ld a2, 24(sp)
  andi sp, sp, -16
  call fnu_main
  li a0, 0
  tail fnu_exit
