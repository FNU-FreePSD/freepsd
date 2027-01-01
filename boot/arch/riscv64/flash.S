.section .text.flash,"ax"
.globl flash_start
flash_start:
  csrw sie, zero
  la sp, flash_stack
  la t0, scratch
  la t1, scratch_end
1:
  sd zero, 0(t0)
  addi t0, t0, 8
  bltu t0, t1, 1b
  tail flash_boot
