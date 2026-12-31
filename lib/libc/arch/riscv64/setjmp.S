#include "DEFS.h"
#include <machine/setjmp.h>

/* Save the callee-saved integer state and the floating point control word. */
.macro SAVE_JMP base, sig
  sd s0, (_JB_S0 * 8)(\base)
  sd s1, (_JB_S1 * 8)(\base)
  sd s2, (_JB_S2 * 8)(\base)
  sd s3, (_JB_S3 * 8)(\base)
  sd s4, (_JB_S4 * 8)(\base)
  sd s5, (_JB_S5 * 8)(\base)
  sd s6, (_JB_S6 * 8)(\base)
  sd s7, (_JB_S7 * 8)(\base)
  sd s8, (_JB_S8 * 8)(\base)
  sd s9, (_JB_S9 * 8)(\base)
  sd s10, (_JB_S10 * 8)(\base)
  sd s11, (_JB_S11 * 8)(\base)
  sd sp, (_JB_SP * 8)(\base)
  sd ra, (_JB_RA * 8)(\base)
  sd \sig, (_JB_SIGFLAG * 8)(\base)
  csrr t1, fcsr
  sd t1, (_JB_FCSR * 8)(\base)
.endm

ENTRY(setjmp)
  mv t0, a0
  li a0, 0
  li a1, 0
  li a7, 21 /* SYS_sigmask */
  ecall
  sd a0, (_JB_SIGMASK * 8)(t0)
  li t1, 0
  SAVE_JMP t0, t1
  li a0, 0
  ret
END(setjmp)

ENTRY(_setjmp)
  mv t0, a0
  li t1, 0
  SAVE_JMP t0, t1
  li a0, 0
  ret
END(_setjmp)

ENTRY(sigsetjmp)
  mv t0, a0
  sw a1, (_JB_SIGFLAG * 8)(t0)
  beqz a1, 1f
  mv t2, a0
  li a0, 0
  li a1, 0
  li a7, 21 /* SYS_sigmask */
  ecall
  sd a0, (_JB_SIGMASK * 8)(t2)
  mv t0, t2
1:
  SAVE_JMP t0, a1
  li a0, 0
  ret
END(sigsetjmp)

.macro RESTORE_JMP base, ret
  ld s0, (_JB_S0 * 8)(\base)
  ld s1, (_JB_S1 * 8)(\base)
  ld s2, (_JB_S2 * 8)(\base)
  ld s3, (_JB_S3 * 8)(\base)
  ld s4, (_JB_S4 * 8)(\base)
  ld s5, (_JB_S5 * 8)(\base)
  ld s6, (_JB_S6 * 8)(\base)
  ld s7, (_JB_S7 * 8)(\base)
  ld s8, (_JB_S8 * 8)(\base)
  ld s9, (_JB_S9 * 8)(\base)
  ld s10, (_JB_S10 * 8)(\base)
  ld s11, (_JB_S11 * 8)(\base)
  ld sp, (_JB_SP * 8)(\base)
  ld ra, (_JB_RA * 8)(\base)
  ld t0, (_JB_FCSR * 8)(\base)
  csrw fcsr, t0
  mv a0, \ret
  ret
.endm

ENTRY(longjmp)
  mv t0, a0
  mv t1, a1
  beqz t1, 1f
  j 2f
1:
  li t1, 1
2:
  ld a0, (_JB_SIGMASK * 8)(t0)
  mv a1, a0
  not a1, a1
  mv t2, t0
  mv t3, t1
  li a7, 21 /* SYS_sigmask */
  ecall
  mv t0, t2
  mv t1, t3
  RESTORE_JMP t0, t1
END(longjmp)

ENTRY(_longjmp)
  mv t0, a0
  mv t1, a1
  bnez t1, 1f
  li t1, 1
1:
  RESTORE_JMP t0, t1
END(_longjmp)

ENTRY(siglongjmp)
  mv t0, a0
  mv t1, a1
  bnez t1, 1f
  li t1, 1
1:
  lw t2, (_JB_SIGFLAG * 8)(t0)
  beqz t2, 3f
  ld a0, (_JB_SIGMASK * 8)(t0)
  mv a1, a0
  not a1, a1
  mv t2, t0
  mv t3, t1
  li a7, 21 /* SYS_sigmask */
  ecall
  mv t0, t2
  mv t1, t3
3:
  RESTORE_JMP t0, t1
END(siglongjmp)
