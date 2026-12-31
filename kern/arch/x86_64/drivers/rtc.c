#include "kclock.h"
#include "acpi.h"
#include "defs.h"
#include "inc/abi.h"
#include "x86.h"

uint mc146818_read(uint reg) {
  outb(IO_RTC, reg);
  return inb(IO_RTC + 1);
}

void mc146818_write(uint reg, uint datum) {
  outb(IO_RTC, reg);
  outb(IO_RTC + 1, datum);
}

#define RTC_REG_A 0x0A
#define RTC_REG_B 0x0B
#define RTC_UIP 0x80 /* update in progress */
#define RTC_SET 0x80 /* register B: updates held */
#define RTC_BIN 0x04 /* register B: set means binary, clear means BCD */
#define RTC_24H 0x02 /* register B: set means 24 hour */
#define RTC_SEC 0x00
#define RTC_MIN 0x02
#define RTC_HOUR 0x04
#define RTC_WDAY 0x06
#define RTC_MDAY 0x07
#define RTC_MON 0x08
#define RTC_YEAR 0x09

static inline uint bcd_to_bin(uint bcd) {
  return (bcd & 0x0F) + ((bcd >> 4) & 0x0F) * 10;
}

static void rtc_wait_not_updating(void) {
  int spins;

  for (spins = 0; spins < 1000000; spins++)
    if ((mc146818_read(RTC_REG_A) & RTC_UIP) == 0)
      return;
}

// a reading, in order: time, century, register B. do not reorder
void rtc_raw_regs(uint8 *regs) {
  int idx = acpi_century_index();

  regs[0] = RTC_SEC;
  regs[1] = RTC_MIN;
  regs[2] = RTC_HOUR;
  regs[3] = RTC_WDAY;
  regs[4] = RTC_MDAY;
  regs[5] = RTC_MON;
  regs[6] = RTC_YEAR;
  regs[7] = idx != 0 ? (uint8)idx : RTC_YEAR;
  regs[8] = RTC_REG_B;
  regs[RTC_RAW] = 0xff;
}

void rtc_raw(uint8 *raw) {
  uint8 regs[RTC_RAW + 1];
  int i;

  rtc_raw_regs(regs);
  rtc_wait_not_updating();
  for (i = 0; i < RTC_RAW; i++)
    raw[i] = (uint8)mc146818_read(regs[i]);
}

int rtc_decode(const uint8 *in, struct fnu_rtctime *t) {
  uint raw[7], century = 0, b = in[8];
  int i, bcd, pm;

  for (i = 0; i < 7; i++)
    raw[i] = in[i];
  if (acpi_century_index() != 0)
    century = in[7];
  bcd = (b & RTC_BIN) == 0;
  pm = (raw[2] & 0x80) != 0;
  raw[2] &= 0x7F;

  t->sec = (uint8)(bcd ? bcd_to_bin(raw[0]) : raw[0]);
  t->min = (uint8)(bcd ? bcd_to_bin(raw[1]) : raw[1]);
  t->hour = (uint8)(bcd ? bcd_to_bin(raw[2]) : raw[2]);
  if ((b & RTC_24H) == 0) {
    if (t->hour == 12)
      t->hour = 0;
    if (pm)
      t->hour = (uint8)(t->hour + 12);
  }
  t->wday = (uint8)((bcd ? bcd_to_bin(raw[3]) : raw[3]) & 0x07);
  t->mday = (uint8)(bcd ? bcd_to_bin(raw[4]) : raw[4]);
  t->mon = (uint8)(bcd ? bcd_to_bin(raw[5]) : raw[5]);
  t->year = (uint16)(bcd ? bcd_to_bin(raw[6]) : raw[6]);
  if (century != 0 && century != 0xFF)
    t->year = (uint16)(t->year + (bcd ? bcd_to_bin(century) : century) * 100);
  else
    t->year = (uint16)(t->year + (t->year < 70 ? 2000 : 1900));

  if (t->mon < 1 || t->mon > 12 || t->mday < 1 || t->mday > 31 ||
      t->hour > 23 || t->min > 59 || t->sec > 60)
    return -1;
  if (t->wday > 6)
    t->wday = 0;
  return 0;
}

int rtc_read(struct fnu_rtctime *t) {
  uint8 raw[RTC_RAW];

  rtc_raw(raw);
  return rtc_decode(raw, t);
}

static inline uint bin_to_bcd(uint bin) { return (bin / 10) << 4 | bin % 10; }

// the writes that set the clock; updates held around them
void rtc_image(int64_t secs, uint8 *p) {
  struct fnu_rtctime t;
  uint b, idx, hour, n = 0;
  int bcd;

  clock_secs_to_ymdhms(secs, &t);
  b = mc146818_read(RTC_REG_B);
  bcd = (b & RTC_BIN) == 0;
  hour = t.hour;
  if ((b & RTC_24H) == 0)
    hour = (hour % 12 == 0 ? 12 : hour % 12);
  hour = bcd ? bin_to_bcd(hour) : hour;
  if ((b & RTC_24H) == 0 && t.hour >= 12)
    hour |= 0x80;
#define PUT(r, v) (p[n++] = (uint8)(r), p[n++] = (uint8)(v))
  PUT(RTC_REG_B, b | RTC_SET);
  PUT(RTC_SEC, bcd ? bin_to_bcd(t.sec) : t.sec);
  PUT(RTC_MIN, bcd ? bin_to_bcd(t.min) : t.min);
  PUT(RTC_HOUR, hour);
  PUT(RTC_WDAY, t.wday + 1u);
  PUT(RTC_MDAY, bcd ? bin_to_bcd(t.mday) : t.mday);
  PUT(RTC_MON, bcd ? bin_to_bcd(t.mon) : t.mon);
  PUT(RTC_YEAR, bcd ? bin_to_bcd(t.year % 100u) : t.year % 100u);
  if ((idx = (uint)acpi_century_index()) != 0)
    PUT(idx, bcd ? bin_to_bcd(t.year / 100u) : t.year / 100u);
  PUT(RTC_REG_B, b);
#undef PUT
  p[n] = 0xff;
}

void rtc_write(int64_t secs) {
  uint8 p[RTC_IMAGE_MAX];
  int i;

  rtc_image(secs, p);
  for (i = 0; p[i] != 0xff; i += 2)
    mc146818_write(p[i], p[i + 1]);
}
