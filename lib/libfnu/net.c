// THE NETWORK'S SMALL THINGS
#include "inc/fnu.h"

int fnu_addr_parse(const char *text, uint8 addr[4]) {
  int i, v, digits;

  for (i = 0; i < 4; i++) {
    for (v = 0, digits = 0; *text >= '0' && *text <= '9'; text++) {
      v = v * 10 + (*text - '0');
      if (++digits > 3 || v > 255)
        return -FNU_ERR_INVALID;
    }
    if (digits == 0)
      return -FNU_ERR_INVALID;
    addr[i] = (uint8)v;
    if (i < 3 && *text++ != '.')
      return -FNU_ERR_INVALID;
  }
  return *text == 0 ? 0 : -FNU_ERR_INVALID;
}

int fnu_waitread(int fd, int ms) {
  struct fnu_ready r = {fd, FNU_READY_IN, 0};
  struct fnu_timespec t = {ms / 1000, (ms % 1000) * 1000000, 0};
  int n;

  if ((n = fnu_ready(&r, 1, &t, 0)) < 0)
    return n;
  return n > 0 && (r.got & FNU_READY_IN) ? 0 : -FNU_ERR_TIMEDOUT;
}

static int hexval(int c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

// one group of 1 to 4 hex digits, then "*pp" points after it
static int group(const char **pp, uint16 *value) {
  const char *p = *pp;
  int digits = 0, v = 0, d;

  while ((d = hexval((unsigned char)*p)) >= 0) {
    if (++digits > 4)
      return 0;
    v = (v << 4) | d;
    p++;
  }
  if (digits == 0)
    return 0;
  *value = (uint16)v;
  *pp = p;
  return 1;
}

static int parse6(const char *text, uint8 *out) {
  char head[64];
  const char *dot = 0, *colon = 0, *p;
  uint16 groups[8] = {0};
  uint8 v4[4];
  int n = 0, gap = -1, i, shift, v4n = 0;
  uint64 len = 0;

  while (text[len]) {
    if (len >= sizeof(head) - 1)
      return 0;
    if (text[len] == '.')
      dot = text + len;
    if (text[len] == ':')
      colon = text + len;
    head[len] = text[len];
    len++;
  }
  if (dot) {
    if (!colon || fnu_addr_parse(colon + 1, v4) < 0)
      return 0;
    v4n = 2;
    len = colon - text;
    if (len && text[len - 1] == ':')
      len++;
  }
  head[len] = 0;
  p = head;
  if (*p == ':') {
    if (p[1] != ':')
      return 0;
    gap = 0;
    p += 2;
  }
  while (*p != 0) {
    if (n + v4n >= 8 || !group(&p, &groups[n]))
      return 0;
    n++;
    if (*p == 0)
      break;
    if (*p != ':')
      return 0;
    if (p[1] == ':') {
      if (gap >= 0)
        return 0;
      gap = n;
      p += 2;
      if (*p == 0)
        break;
    } else if (*++p == 0)
      return 0;
  }
  if (gap >= 0) {
    shift = 8 - v4n - n;
    if (shift <= 0)
      return 0;
    for (i = n - 1; i >= gap; i--)
      groups[i + shift] = groups[i];
    for (i = gap; i < gap + shift; i++)
      groups[i] = 0;
    n += shift;
  } else if (n + v4n != 8)
    return 0;
  if (v4n != 0) {
    groups[6] = (uint16)((v4[0] << 8) | v4[1]);
    groups[7] = (uint16)((v4[2] << 8) | v4[3]);
  }
  for (i = 0; i < 8; i++) {
    out[i * 2] = (uint8)(groups[i] >> 8);
    out[i * 2 + 1] = (uint8)(groups[i] & 0xff);
  }
  return 1;
}

int fnu_addr6_parse(const char *text, uint8 addr[16]) {
  return parse6(text, addr) ? 0 : -FNU_ERR_INVALID;
}
