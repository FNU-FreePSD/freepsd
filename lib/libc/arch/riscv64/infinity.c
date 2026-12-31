#include <math.h>

/* bytes for +Infinity in IEEE double format */
char __infinity[] __attribute__((__aligned__(sizeof(double)))) =
    { 0, 0, 0, 0, 0, 0, (char)0xf0, 0x7f };
