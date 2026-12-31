/* Long double entry points for RISC-V, computed with double precision. */
#include <complex.h>
#include <math.h>

long double acoshl(long double x) { return acosh((double)x); }
long double acosl(long double x) { return acos((double)x); }
long double asinhl(long double x) { return asinh((double)x); }
long double asinl(long double x) { return asin((double)x); }
long double atan2l(long double y, long double x) { return atan2((double)y, (double)x); }
long double atanhl(long double x) { return atanh((double)x); }
long double atanl(long double x) { return atan((double)x); }
long double cbrtl(long double x) { return cbrt((double)x); }
long double ceill(long double x) { return ceil((double)x); }
long double copysignl(long double x, long double y) { return copysign((double)x, (double)y); }
long double coshl(long double x) { return cosh((double)x); }
long double cosl(long double x) { return cos((double)x); }
long double erfcl(long double x) { return erfc((double)x); }
long double erfl(long double x) { return erf((double)x); }
long double exp2l(long double x) { return exp2((double)x); }
long double expl(long double x) { return exp((double)x); }
long double expm1l(long double x) { return expm1((double)x); }
long double fabsl(long double x) { return fabs((double)x); }
long double fdiml(long double x, long double y) { return fdim((double)x, (double)y); }
long double floorl(long double x) { return floor((double)x); }
long double fmal(long double x, long double y, long double z) { return (double)x * (double)y + (double)z; }
long double fmaxl(long double x, long double y) { return fmax((double)x, (double)y); }
long double fminl(long double x, long double y) { return fmin((double)x, (double)y); }
long double fmodl(long double x, long double y) { return fmod((double)x, (double)y); }
long double frexpl(long double x, int *e) { return frexp((double)x, e); }
long double hypotl(long double x, long double y) { return hypot((double)x, (double)y); }
int ilogbl(long double x) { return ilogb((double)x); }
long double ldexpl(long double x, int e) { return ldexp((double)x, e); }
long double lgammal(long double x) { return lgamma((double)x); }
long double lgammal_r(long double x, int *s) { return lgamma_r((double)x, s); }
long long llrintl(long double x) { return llrint((double)x); }
long long llroundl(long double x) { return llround((double)x); }
long double log10l(long double x) { return log10((double)x); }
long double log1pl(long double x) { return log1p((double)x); }
long double log2l(long double x) { return log2((double)x); }
long double logbl(long double x) { return logb((double)x); }
long double logl(long double x) { return log((double)x); }
long lrintl(long double x) { return lrint((double)x); }
long lroundl(long double x) { return lround((double)x); }
long double modfl(long double x, long double *i) { double ip; long double r = modf((double)x, &ip); *i = ip; return r; }
long double nanl(const char *s) { return nan(s); }
long double nearbyintl(long double x) { return nearbyint((double)x); }
long double nextafterl(long double x, long double y) { return nextafter((double)x, (double)y); }
long double nexttowardl(long double x, long double y) { return nextafter((double)x, (double)y); }
long double powl(long double x, long double y) { return pow((double)x, (double)y); }
long double remainderl(long double x, long double y) { return remainder((double)x, (double)y); }
long double remquol(long double x, long double y, int *q) { return remquo((double)x, (double)y, q); }
long double rintl(long double x) { return rint((double)x); }
long double roundl(long double x) { return round((double)x); }
long double scalblnl(long double x, long n) { return scalbln((double)x, n); }
long double scalbnl(long double x, int n) { return scalbn((double)x, n); }
long double sinhl(long double x) { return sinh((double)x); }
long double sinl(long double x) { return sin((double)x); }
long double sqrtl(long double x) { return sqrt((double)x); }
long double tanhl(long double x) { return tanh((double)x); }
long double tanl(long double x) { return tan((double)x); }
long double tgammal(long double x) { return tgamma((double)x); }
long double truncl(long double x) { return trunc((double)x); }

/* Complex long double functions mapped to the double versions. */
long double complex cacosl(long double complex z) { return cacos((double complex)z); }
long double complex cacoshl(long double complex z) { return cacosh((double complex)z); }
long double complex casinl(long double complex z) { return casin((double complex)z); }
long double complex casinhl(long double complex z) { return casinh((double complex)z); }
long double complex catanl(long double complex z) { return catan((double complex)z); }
long double complex catanhl(long double complex z) { return catanh((double complex)z); }
long double complex ccosl(long double complex z) { return ccos((double complex)z); }
long double complex ccoshl(long double complex z) { return ccosh((double complex)z); }
long double complex cexpl(long double complex z) { return cexp((double complex)z); }
long double complex clog10l(long double complex z) { return clog((double complex)z); }
long double complex clogl(long double complex z) { return clog((double complex)z); }
long double complex conjl(long double complex z) { return conj((double complex)z); }
long double complex cprojl(long double complex z) { return (long double complex)cproj((double complex)z); }
long double complex cpowl(long double complex x, long double complex y) { return cpow((double complex)x, (double complex)y); }
long double complex csinl(long double complex z) { return csin((double complex)z); }
long double complex csinhl(long double complex z) { return csinh((double complex)z); }
long double complex csqrtl(long double complex z) { return csqrt((double complex)z); }
long double complex ctanl(long double complex z) { return ctan((double complex)z); }
long double complex ctanhl(long double complex z) { return ctanh((double complex)z); }
long double cabsl(long double complex z) { return cabs((double complex)z); }
long double cargl(long double complex z) { return carg((double complex)z); }
long double cimagl(long double complex z) { return cimag((double complex)z); }
long double creall(long double complex z) { return creal((double complex)z); }
