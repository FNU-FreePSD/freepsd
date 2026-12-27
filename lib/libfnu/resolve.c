// NAMES TO ADDRESSES
#include "inc/fnu.h"

#define HOSTS "/etc/hosts"
#define SERVERS_MAX 4
#define NAMELEN_MAX 253
#define PACKET 512
#define LINE 512
#define DNS_PORT 53
#define T_A 1
#define T_AAAA 28
#define C_IN 1

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c; }

static int same(const char *a, const char *b) {
  while (*a != 0 && lower(*a) == lower(*b)) {
    a++;
    b++;
  }
  return *a == 0 && *b == 0;
}

static int blank(int c) { return c == ' ' || c == '\t'; }

static int width(int type) { return type == T_AAAA ? 16 : 4; }

static int parse(const char *text, int type, uint8 *addr, uint32 *scope) {
  char literal[64];
  int i;
  uint32 zone = 0;

  if (type == T_A)
    return fnu_addr_parse(text, addr);
  for (i = 0; text[i] && text[i] != '%'; i++) {
    if (i >= (int)sizeof(literal) - 1)
      return -FNU_ERR_INVALID;
    literal[i] = text[i];
  }
  literal[i] = 0;
  if (text[i]) {
    while (text[++i]) {
      if (text[i] < '0' || text[i] > '9')
        return -FNU_ERR_INVALID;
      zone = zone * 10 + (text[i] - '0');
      if (zone > 255) // lwIP netif index
        return -FNU_ERR_INVALID;
    }
    if (!zone || !scope)
      return -FNU_ERR_INVALID;
  }
  if (fnu_addr6_parse(literal, addr) < 0)
    return -FNU_ERR_INVALID;
  if (scope)
    *scope = zone;
  return 0;
}

static int hosts_line(char *line, const char *name, int type, uint8 *addr, uint32 *scope) {
  char *p = line, *word, *cut;
  char *address;

  for (cut = line; *cut != 0 && *cut != '#'; cut++)
    ;
  *cut = 0;
  while (blank(*p))
    p++;
  for (word = p; *p != 0 && !blank(*p); p++)
    ;
  if (*p == 0)
    return 0;
  *p++ = 0;
  address = word;
  for (;;) {
    while (blank(*p))
      p++;
    if (*p == 0)
      return 0;
    for (word = p; *p != 0 && !blank(*p); p++)
      ;
    if (*p != 0)
      *p++ = 0;
    if (same(word, name))
      return parse(address, type, addr, scope) == 0;
  }
}

static int from_hosts(const char *name, int type, uint8 *addr, uint32 *scope) {
  char chunk[1024], line[LINE];
  struct fnu_segment seg = {chunk, sizeof(chunk)};
  int fd, used = 0, found = 0, i;
  long n;

  if ((fd = fnu_open(FNU_FD_CWD, HOSTS, FNU_OPEN_READ | FNU_OPEN_SYSFILE, 0)) < 0)
    return 0;
  while (!found && (n = fnu_read(fd, &seg, 1, FNU_IO_HERE)) > 0)
    for (i = 0; i < n && !found; i++) {
      if (chunk[i] != '\n') {
        if (used < LINE - 1)
          line[used++] = chunk[i];
        continue;
      }
      line[used] = 0;
      used = 0;
      found = hosts_line(line, name, type, addr, scope);
    }
  if (!found && used > 0) {
    line[used] = 0;
    found = hosts_line(line, name, type, addr, scope);
  }
  fnu_close(fd);
  return found;
}

union server {
  struct fnu_inetaddr v4;
  struct fnu_inet6addr v6;
};

static int servers(union server *out, int type) {
  char text[256];
  const char *key = type == T_A ? "net.inet.dns.servers" : "net.inet6.dns.servers";
  uint64 len = sizeof(text);
  int n = 0, i = 0, start;

  if (fnu_sysctl(key, text, &len, 0, 0) < 0)
    return 0;
  text[sizeof(text) - 1] = 0;
  while (text[i] && n < SERVERS_MAX) {
    while (text[i] == ' ')
      i++;
    start = i;
    while (text[i] && text[i] != ' ')
      i++;
    if (text[i])
      text[i++] = 0;
    union server *s = &out[n];
    if (type == T_A) {
      if (fnu_addr_parse(text + start, s->v4.addr) < 0)
        continue;
      s->v4.len = sizeof(s->v4);
      s->v4.family = FNU_NET_INET;
      s->v4.port = (uint16)((DNS_PORT >> 8) | (DNS_PORT << 8));
    } else {
      if (parse(text + start, type, s->v6.addr, &s->v6.scope_id) < 0)
        continue;
      s->v6.len = sizeof(s->v6);
      s->v6.family = FNU_NET_INET6;
      s->v6.port = (uint16)((DNS_PORT >> 8) | (DNS_PORT << 8));
    }
    n++;
  }
  return n;
}

static int query(uint8 *q, const char *name, uint16 id, int type) {
  int len = 12, label, i;

  for (i = 0; i < 12; i++)
    q[i] = 0;
  q[0] = (uint8)(id >> 8);
  q[1] = (uint8)id;
  q[2] = 0x01; // RD
  q[5] = 1;    // one question
  while (*name != 0) {
    for (label = 0; name[label] != 0 && name[label] != '.'; label++)
      ;
    if (label == 0 || label > 63)
      return -FNU_ERR_INVALID;
    q[len++] = (uint8)label;
    for (i = 0; i < label; i++)
      q[len++] = (uint8)name[i];
    name += label;
    if (*name == '.')
      name++;
  }
  q[len++] = 0;
  q[len++] = 0;
  q[len++] = (uint8)type;
  q[len++] = 0;
  q[len++] = C_IN;
  return len;
}

static int skip_name(const uint8 *p, int at, int len) {
  while (at < len) {
    if (p[at] == 0)
      return at + 1;
    if ((p[at] & 0xc0) == 0xc0)
      return at + 2 <= len ? at + 2 : -1;
    at += p[at] + 1;
  }
  return -1;
}

static uint16 be16(const uint8 *p) { return (uint16)((p[0] << 8) | p[1]); }

static int answer(const uint8 *p, int len, const uint8 *q, int qlen,
                  int wanted, uint8 *addr) {
  int at, an, i;

  if (len < qlen || be16(p) != be16(q) || (p[2] & 0xf8) != 0x80 ||
      be16(p + 4) != 1)
    return -1;
  // Match the echoed question including QTYPE and QCLASS.
  for (at = 12; at < qlen; at++)
    if (lower(p[at]) != lower(q[at]))
      return -1;
  if (p[2] & 0x02) // truncated
    return -2;
  if ((p[3] & 0x0f) == 3)
    return 0;
  if ((p[3] & 0x0f) != 0)
    return -2;
  an = be16(p + 6);
  for (i = 0; i < an; i++) {
    uint16 type, class, rdlen;

    if ((at = skip_name(p, at, len)) < 0 || at + 10 > len)
      return -1;
    type = be16(p + at);
    class = be16(p + at + 2);
    rdlen = be16(p + at + 8);
    at += 10;
    if (at + rdlen > len)
      return -1;
    if (type == wanted && class == C_IN && rdlen == width(wanted)) {
      for (int j = 0; j < rdlen; j++)
        addr[j] = p[at + j];
      return 1;
    }
    at += rdlen;
  }
  return 0;
}

static int same_server(const union server *a, const union server *b) {
  int v6 = a->v4.family == FNU_NET_INET6;
  const uint8 *x = v6 ? a->v6.addr : a->v4.addr;
  const uint8 *y = v6 ? b->v6.addr : b->v4.addr;

  if (a->v4.family != b->v4.family || a->v4.port != b->v4.port ||
      (v6 && a->v6.scope_id != b->v6.scope_id))
    return 0;
  for (int i = 0; i < (v6 ? 16 : 4); i++)
    if (x[i] != y[i])
      return 0;
  return 1;
}

static int ask(int fd, union server *to, const uint8 *q, int qlen,
               int ms, int type, uint8 *addr) {
  union server from;
  struct fnu_segment seg;
  struct fnu_msg m;
  uint8 reply[PACKET];
  long n;
  int r;

  seg.base = (void *)q;
  seg.len = (uint64)qlen;
  m.iov = &seg;
  m.iovcnt = 1;
  m.flags = 0;
  m.addr = to;
  m.addrlen = to->v4.len;
  m.nfds = 0;
  m.fds = 0;
  if ((n = fnu_send(fd, &m, 0)) < 0)
    return (int)n;
  for (;;) {
    if ((r = fnu_waitread(fd, ms)) < 0)
      return r;
    seg.base = reply;
    seg.len = sizeof(reply);
    m.addr = &from;
    m.addrlen = sizeof(from);
    if ((n = fnu_recv(fd, &m, 0)) < 0)
      return (int)n;
    if (m.addrlen != to->v4.len || !same_server(to, &from))
      continue;
    if ((r = answer(reply, (int)n, q, qlen, type, addr)) == -2)
      return -FNU_ERR_REFUSED;
    if (r >= 0)
      return r ? 0 : -FNU_ERR_NOTFOUND;
  }
}

static int resolve(const char *name, int type, uint8 *addr, uint32 *scope, int ms) {
  union server list[2 * SERVERS_MAX] = {0};
  uint8 q[PACKET];
  int nserv, qlen, fd, r = -FNU_ERR_NOTFOUND, round, i, each;
  uint16 id;

  for (i = 0; name[i] != 0; i++)
    if (i >= NAMELEN_MAX)
      return -FNU_ERR_NAMETOOLONG;
  if (i == 0 || ms <= 0)
    return -FNU_ERR_INVALID;
  if (scope)
    *scope = 0;
  if (parse(name, type, addr, scope) == 0)
    return 0;
  for (i = 0; name[i]; i++)
    if (name[i] == ':' || name[i] == '%')
      return -FNU_ERR_INVALID;
  if (from_hosts(name, type, addr, scope))
    return 0;
  nserv = servers(list, type);
  nserv += servers(list + nserv, type == T_A ? T_AAAA : T_A);
  if (!nserv)
    return -FNU_ERR_NOTFOUND;
  if ((r = fnu_random(&id, sizeof(id))) < 0)
    return r;
  if ((qlen = query(q, name, id, type)) < 0)
    return qlen;
  each = ms / (2 * nserv);
  if (each < 1)
    each = 1;
  for (round = 0; round < 2; round++)
    for (i = 0; i < nserv; i++) {
      fd = fnu_socket(list[i].v4.family, FNU_SOCKET_DATAGRAM, 0);
      if (fd < 0) {
        r = fd;
        continue;
      }
      r = ask(fd, &list[i], q, qlen, each, type, addr);
      fnu_close(fd);
      if (r == 0 || r == -FNU_ERR_NOTFOUND)
        return r;
    }
  return r;
}

int fnu_resolve(const char *name, uint8 addr[4], int ms) {
  return resolve(name, T_A, addr, 0, ms);
}

int fnu_resolve6(const char *name, uint8 addr[16], uint32 *scope, int ms) {
  return resolve(name, T_AAAA, addr, scope, ms);
}
