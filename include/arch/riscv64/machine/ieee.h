#pragma once
// Little-endian binary32, binary64 and binary128.
#define SNG_EXPBITS 8
#define SNG_FRACBITS 23
#define DBL_EXPBITS 11
#define DBL_FRACHBITS 20
#define DBL_FRACLBITS 32
#define DBL_FRACBITS 52
#define EXT_EXPBITS 15
#define EXT_FRACHBITS 48
#define EXT_FRACLBITS 64
#define EXT_FRACBITS 112
#define SNG_EXP_INFNAN 255
#define DBL_EXP_INFNAN 2047
#define EXT_EXP_INFNAN 32767
#define SNG_EXP_BIAS 127
#define DBL_EXP_BIAS 1023
#define EXT_EXP_BIAS 16383
struct ieee_single { unsigned sng_frac:23, sng_exp:8, sng_sign:1; };
struct ieee_double { unsigned dbl_fracl, dbl_frach:20, dbl_exp:11, dbl_sign:1; };
struct ieee_ext { unsigned long ext_fracl, ext_frach:48, ext_exp:15, ext_sign:1; };
#define EXT_TO_ARRAY32(p,a) do { (a)[0]=(unsigned)(p)->ext_fracl; \
 (a)[1]=(p)->ext_fracl>>32; (a)[2]=(unsigned)(p)->ext_frach; \
 (a)[3]=(p)->ext_frach>>32; } while (0)
