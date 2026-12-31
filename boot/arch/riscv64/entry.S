.section .text.boot,"ax"
.globl _start
_start:
  csrw sie, zero
  la sp, stack_top
  la t0, bss_start
  la t1, bss_end
1:
  bgeu t0, t1, 2f
  sd zero, 0(t0)
  addi t0, t0, 8
  j 1b
2:
  la tp, cpus
  call rv_boot
3:
  wfi
  j 3b

# SBI HSM starts with paging disabled, a1 points at the per-hart bootstrap.
.globl rv_secondary
rv_secondary:
  csrw sie, zero
  csrw sscratch, zero
  fence r,rw
  ld sp, 0(a1)
  ld tp, 8(a1)
  tail rv_secondary_main
