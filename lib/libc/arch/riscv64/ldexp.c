#include <math.h>
#include <sys/types.h>

double ldexp(double value, int exp) {
  union { double d; uint64_t u; } p;

  if (value == 0.0 || !isfinite(value) || exp == 0)
    return value;
  while (exp > 1023) {
    value *= 0x1p1023;
    exp -= 1023;
    if (!isfinite(value) || value == 0.0)
      return value;
  }
  while (exp < -1022) {
    value *= 0x1p-1022;
    exp += 1022;
    if (!isfinite(value) || value == 0.0)
      return value;
  }
  p.u = (uint64_t)(exp + 1023) << 52;
  return value * p.d;
}
