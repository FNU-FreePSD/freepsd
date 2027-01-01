.text
.balign 4
.globl rv_trap
rv_trap:
  # sscratch is zero in supervisor mode, the kernel stack top in user mode.
  csrrw sp, sscratch, sp
  bnez sp, 1f
  csrrw sp, sscratch, sp
  addi sp, sp, -272
  sd t0, 40(sp)
  addi t0, sp, 272
  j 2f
1:
  addi sp, sp, -272
  sd t0, 40(sp)
  csrrw t0, sscratch, zero
2:
  sd zero, 0(sp)
  sd ra, 8(sp)
  sd t0, 16(sp)
  sd gp, 24(sp)
  sd tp, 32(sp)
  csrr t0, sstatus
  andi t0, t0, 256
  bnez t0, 3f
  ld tp, 272(sp)
3:
  .irp n,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    sd x\n, (8*\n)(sp)
  .endr
  csrr t0, sepc
  sd t0, 256(sp)
  csrr t0, sstatus
  sd t0, 264(sp)
  mv a0, sp
  csrr a1, scause
  csrr a2, stval
  call rv_dispatch
.globl trapret
trapret:
  csrci sstatus, 2
  ld t0, 256(sp)
  csrw sepc, t0
  ld t0, 264(sp)
  li t1, 0x6000
  not t1, t1
  and t0, t0, t1
  li t1, 0x2000
  or t0, t0, t1
  csrw sstatus, t0
  andi t0, t0, 256
  bnez t0, 1f
  addi t0, sp, 272
  csrw sscratch, t0
  ld tp, 32(sp)
1:
  ld ra, 8(sp)
  ld gp, 24(sp)
  .irp n,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    ld x\n, (8*\n)(sp)
  .endr
  ld sp, 16(sp)
  sret

.globl swtch
swtch:
  addi sp, sp, -112
  sd ra, 0(sp)
  .irp n,0,1,2,3,4,5,6,7,8,9,10,11
    sd s\n, (8+8*\n)(sp)
  .endr
  sd sp, 0(a0)
  mv sp, a1
  ld ra, 0(sp)
  .irp n,0,1,2,3,4,5,6,7,8,9,10,11
    ld s\n, (8+8*\n)(sp)
  .endr
  addi sp, sp, 112
  ret

.globl rv_first
rv_first:
  jalr s0
  j trapret

#include "inc/syscall.h"
.section .rodata
.balign 4
.globl sigcode, sigcoderet, esigcode
sigcode:
  jalr t0
  addi a0, sp, 24
  li a7, SYS_sigreturn
  ecall
sigcoderet:
  unimp
esigcode:

// Save the kernel continuation in the image, away from the unpack stack.
.section .bss
.balign 16
hib_context:
  .skip 144
.text
.globl rv_savecpu
rv_savecpu:
  la t0, hib_context
  sd ra, 0(t0)
  sd sp, 8(t0)
  sd tp, 16(t0)
  csrr t1, satp
  sd t1, 24(t0)
  csrr t1, sstatus
  sd t1, 32(t0)
  csrr t1, sie
  sd t1, 40(t0)
  .irp n,0,1,2,3,4,5,6,7,8,9,10,11
    sd s\n, (48+8*\n)(t0)
  .endr
  li a0, 0
  ret

// Code, scratch space and physical RAM are identity mapped on virt.
.globl hib_switch
hib_switch:
  mv sp, a1
  csrw satp, a0
  sfence.vma
  mv a0, a3
  jr a2

.globl hib_resume_jump
hib_resume_jump:
  fence.i
  la t0, hib_context
  ld t1, 24(t0)
  csrw satp, t1
  sfence.vma
  ld ra, 0(t0)
  ld sp, 8(t0)
  ld tp, 16(t0)
  ld t1, 32(t0)
  csrw sstatus, t1
  ld t1, 40(t0)
  csrw sie, t1
  .irp n,0,1,2,3,4,5,6,7,8,9,10,11
    ld s\n, (48+8*\n)(t0)
  .endr
  # a0 carries the new boot hart and PLIC context from the unpack stack.
  ret
