#ifndef FREEPSD_KCLOCK_H
#define FREEPSD_KCLOCK_H

#include "inc/types.h"

#include <machine/rtc.h>

struct fnu_rtctime;
int rtc_read(struct fnu_rtctime *t);
void rtc_write(int64_t secs);
void rtc_image(int64_t secs, uint8 *p);
void rtc_raw(uint8 *raw);
int rtc_decode(const uint8 *raw, struct fnu_rtctime *t);

void rtc_trace(uint value);
void rtc_trace_image(uint value, uint8 *image);
int rtc_traced(void);
void rtc_raw_regs(uint8 *regs);
void clock_woke(const uint8 *raw);
void clock_asleep_at(int64_t wall);
void rtc_untrace(void);
void clock_base(int64_t secs);

#endif /* FREEPSD_KCLOCK_H */
