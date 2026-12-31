.text
.balign 4
.globl fpusave
fpusave:
  .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    fsd f\n, (8*\n)(a0)
  .endr
  csrr t0, fcsr
  sw t0, 256(a0)
  ret

.globl fpurestore
fpurestore:
  .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    fld f\n, (8*\n)(a0)
  .endr
  lw t0, 256(a0)
  csrw fcsr, t0
  ret

.globl fpuclear
fpuclear:
  .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    fmv.d.x f\n, zero
  .endr
  csrw fcsr, zero
  ret

.globl fpuinit
fpuinit:
  csrr t0, sstatus
  li t1, 3
  slli t1, t1, 13
  or t0, t0, t1
  csrw sstatus, t0
  ret
