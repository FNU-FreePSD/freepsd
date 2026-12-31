#ifndef _MACHINE_IEEEFP_H_
#define _MACHINE_IEEEFP_H_

typedef int fp_except;
#define FP_X_INV 0x10
#define FP_X_DNML 0x02
#define FP_X_DZ 0x08
#define FP_X_OFL 0x04
#define FP_X_UFL 0x02
#define FP_X_IMP 0x01

typedef enum {
    FP_RN = 0,
    FP_RM = 2,
    FP_RP = 3,
    FP_RZ = 1
} fp_rnd;

#endif /* _MACHINE_IEEEFP_H_ */
