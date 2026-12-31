/* Floating point control and classification for the RISC-V libc. */
#include <sys/types.h>
#include <machine/ieee.h>
#include <math.h>
#include <ieeefp.h>

static unsigned long get_fcsr(void) {
  unsigned long v;
  __asm__ volatile("csrr %0, fcsr" : "=r"(v));
  return v;
}

static void set_fcsr(unsigned long v) {
  __asm__ volatile("csrw fcsr, %0" : : "r"(v) : "memory");
}

int __flt_rounds(void) {
  static const char map[8] = {1, 0, 3, 2, 1, 0, 3, 2};
  return map[(get_fcsr() >> 5) & 7];
}

fp_except fpgetmask(void) { return (fp_except)(~get_fcsr() & 0x1f); }

fp_except fpsetmask(fp_except mask) {
  unsigned long fcsr = get_fcsr();
  unsigned long old = ~fcsr & 0x1f;
  fcsr = (fcsr & ~0x1fUL) | (~(unsigned long)mask & 0x1f);
  set_fcsr(fcsr);
  return (fp_except)old;
}

fp_rnd fpgetround(void) { return (fp_rnd)((get_fcsr() >> 5) & 7); }

fp_rnd fpsetround(fp_rnd round) {
  unsigned long fcsr = get_fcsr();
  fp_rnd old = (fp_rnd)((fcsr >> 5) & 7);
  fcsr = (fcsr & ~(7UL << 5)) | ((unsigned long)round << 5);
  set_fcsr(fcsr);
  return old;
}

fp_except fpgetsticky(void) { return (fp_except)(get_fcsr() & 0x1f); }

fp_except fpsetsticky(fp_except sticky) {
  unsigned long fcsr = get_fcsr();
  fp_except old = (fp_except)(fcsr & 0x1f);
  fcsr = (fcsr & ~0x1fUL) | ((unsigned long)sticky & 0x1f);
  set_fcsr(fcsr);
  return old;
}

int __fpclassifyl(long double e) {
  struct ieee_ext *p = (struct ieee_ext *)&e;
  if (p->ext_exp == 0)
    return (p->ext_frach == 0 && p->ext_fracl == 0) ? FP_ZERO : FP_SUBNORMAL;
  if (p->ext_exp == EXT_EXP_INFNAN)
    return (p->ext_frach == 0 && p->ext_fracl == 0) ? FP_INFINITE : FP_NAN;
  return FP_NORMAL;
}

int __isfinitel(long double e) {
  struct ieee_ext *p = (struct ieee_ext *)&e;
  return p->ext_exp != EXT_EXP_INFNAN;
}

int __isinfl(long double e) {
  struct ieee_ext *p = (struct ieee_ext *)&e;
  return p->ext_exp == EXT_EXP_INFNAN && p->ext_frach == 0 && p->ext_fracl == 0;
}

int __isnanl(long double e) {
  struct ieee_ext *p = (struct ieee_ext *)&e;
  return p->ext_exp == EXT_EXP_INFNAN && (p->ext_frach != 0 || p->ext_fracl != 0);
}

int __isnormall(long double e) {
  struct ieee_ext *p = (struct ieee_ext *)&e;
  return p->ext_exp != 0 && p->ext_exp != EXT_EXP_INFNAN;
}

int __signbitl(long double e) {
  struct ieee_ext *p = (struct ieee_ext *)&e;
  return p->ext_sign;
}
