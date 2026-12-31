#include <math.h>

/* bytes for qNaN in IEEE single format */
char __nan[] __attribute__((__aligned__(sizeof(float)))) =
    { 0, 0, (char)0xc0, 0x7f };
