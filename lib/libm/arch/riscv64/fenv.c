/* Floating point environment for the RISC-V userland. */
#include <fenv.h>

fenv_t __fe_dfl_env = 0;

static unsigned long get_fcsr(void) {
  unsigned long v;
  __asm__ volatile("csrr %0, fcsr" : "=r"(v));
  return v;
}

static void set_fcsr(unsigned long v) {
  __asm__ volatile("csrw fcsr, %0" : : "r"(v) : "memory");
}

int feclearexcept(int excepts) {
  excepts &= FE_ALL_EXCEPT;
  set_fcsr(get_fcsr() & ~(unsigned long)excepts);
  return 0;
}

int fegetexceptflag(fexcept_t *flagp, int excepts) {
  *flagp = (fexcept_t)(get_fcsr() & excepts & FE_ALL_EXCEPT);
  return 0;
}

int fesetexceptflag(const fexcept_t *flagp, int excepts) {
  unsigned long fcsr = get_fcsr();
  fcsr &= ~(unsigned long)(excepts & FE_ALL_EXCEPT);
  fcsr |= *flagp & excepts & FE_ALL_EXCEPT;
  set_fcsr(fcsr);
  return 0;
}

int feraiseexcept(int excepts) {
  set_fcsr(get_fcsr() | (excepts & FE_ALL_EXCEPT));
  return 0;
}

int fetestexcept(int excepts) {
  return (int)(get_fcsr() & excepts & FE_ALL_EXCEPT);
}

int fegetround(void) {
  return (int)((get_fcsr() >> 5) & 7);
}

int fesetround(int round) {
  if (round < 0 || round > 4)
    return 1;
  unsigned long fcsr = get_fcsr();
  fcsr = (fcsr & ~(7UL << 5)) | ((unsigned long)round << 5);
  set_fcsr(fcsr);
  return 0;
}

int fegetenv(fenv_t *envp) {
  *envp = get_fcsr();
  return 0;
}

int feholdexcept(fenv_t *envp) {
  unsigned long fcsr = get_fcsr();
  *envp = fcsr;
  set_fcsr(fcsr & ~(unsigned long)FE_ALL_EXCEPT);
  return 0;
}

int fesetenv(const fenv_t *envp) {
  set_fcsr(*envp);
  return 0;
}

int feupdateenv(const fenv_t *envp) {
  unsigned long raised = get_fcsr() & FE_ALL_EXCEPT;
  set_fcsr((*envp & ~(unsigned long)FE_ALL_EXCEPT) | raised);
  return 0;
}

/* RISC-V has no floating-point trap enables. */
int feenableexcept(int mask) { (void)mask; return 0; }
int fedisableexcept(int mask) { (void)mask; return 0; }

DEF_STD(feclearexcept);
DEF_STD(feraiseexcept);
DEF_STD(fesetexceptflag);
DEF_STD(fetestexcept);
DEF_STD(fegetround);
DEF_STD(fesetround);
DEF_STD(fegetenv);
DEF_STD(feholdexcept);
DEF_STD(fesetenv);
DEF_STD(feupdateenv);
