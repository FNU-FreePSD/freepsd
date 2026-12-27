#include <stdio.h>
#include <fnu/net.h>
#include <fnu/sys.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#define TCP_PORT 7711
#define UDP_PORT 7712

static int bad;

static void check(int ok, const char *what) {
  if (ok)
    printf("inet6test: %s ok\n", what);
  else
    printf("inet6test: %s FAILED (%s)\n", what, strerror(errno));
  if (!ok)
    bad = 1;
}

static socklen_t loopback6(struct sockaddr_in6 *sin6, int port) {
  memset(sin6, 0, sizeof(*sin6));
  sin6->sin6_len = sizeof(*sin6);
  sin6->sin6_family = AF_INET6;
  sin6->sin6_port = htons(port);
  inet_pton(AF_INET6, "::1", &sin6->sin6_addr);
  return sizeof(*sin6);
}

// text to address and back
static void text(void) {
  static const struct {
    const char *in, *out;
  } round[] = {
      {"::", "::"},
      {"::1", "::1"},
      {"fe80::1", "fe80::1"},
      {"2001:db8::1", "2001:db8::1"},
      {"2001:0db8:0000:0000:0000:0000:0000:0001", "2001:db8::1"},
      {"1:2:3:4:5:6:7:8", "1:2:3:4:5:6:7:8"},
      {"::ffff:192.0.2.1", "::ffff:c000:201"},
  };
  struct in6_addr a;
  char buf[INET6_ADDRSTRLEN];
  size_t i;
  int ok = 1;

  for (i = 0; i < sizeof(round) / sizeof(round[0]); i++) {
    memset(&a, 0, sizeof(a));
    if (inet_pton(AF_INET6, round[i].in, &a) != 1 ||
        inet_ntop(AF_INET6, &a, buf, sizeof(buf)) == 0 ||
        strcmp(buf, round[i].out) != 0) {
      printf("inet6test: '%s' gave '%s'\n", round[i].in, buf);
      ok = 0;
    }
  }
  check(ok, "IPv6 text and back");
  check(inet_pton(AF_INET6, "1:2:3:4:5:6:7:8:9", &a) == 0 &&
            inet_pton(AF_INET6, ":::1", &a) == 0 &&
            inet_pton(AF_INET6, "2001:db8::1::2", &a) == 0,
        "bad text is refused");
}

static int has_socket(int kind, int port, const char *state) {
  struct fnu_netentry *table;
  int count = fnu_netentries(&table), found = 0;
  if (count < 0)
    return 0;
  for (int i = 0; i < count; i++) {
    const struct fnu_netentry *row = &table[i];
    if (row->kind == kind && row->local.family == FNU_NET_INET6 &&
        row->local.port == port && !strcmp(row->state, state) &&
        !memcmp(row->local.address, &in6addr_loopback, 16))
      found = 1;
  }
  fnu_table_free(table);
  return found;
}

static void stream(void) {
  struct sockaddr_in6 sin6;
  socklen_t len;
  int l, c, s, one = 1;
  char buf[32];

  len = sizeof(sin6);
  s = socket(AF_INET6, SOCK_STREAM, 0);
  check(s >= 0 && getsockname(s, (struct sockaddr *)&sin6, &len) == 0 &&
            sin6.sin6_family == AF_INET6 && sin6.sin6_len == sizeof(sin6),
        "an unbound socket names itself in IPv6");
  close(s);

  l = socket(AF_INET6, SOCK_STREAM, 0);
  check(l >= 0, "an IPv6 stream socket");
  if (l < 0)
    return;
  setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  len = loopback6(&sin6, TCP_PORT);
  check(bind(l, (struct sockaddr *)&sin6, len) == 0 && listen(l, 4) == 0,
        "a listener on ::1");
  c = socket(AF_INET6, SOCK_STREAM, 0);
  check(connect(c, (struct sockaddr *)&sin6, len) == 0, "connected");
  check((s = accept(l, 0, 0)) >= 0, "accepted");
  check(has_socket(FNU_NET_TCP, TCP_PORT, "LISTEN") &&
            has_socket(FNU_NET_TCP, TCP_PORT, "ESTABLISHED"),
        "network table shows listener and active IPv6 connection");
  check(send(c, "ipv6", 4, 0) == 4, "sent");
  check(recv(s, buf, sizeof(buf), 0) == 4 && memcmp(buf, "ipv6", 4) == 0,
        "and it arrived");
  close(s);
  close(c);
  close(l);
}

static void dgram(void) {
  struct sockaddr_in6 sin6;
  socklen_t len;
  char buf[32];
  int a, b;

  a = socket(AF_INET6, SOCK_DGRAM, 0);
  b = socket(AF_INET6, SOCK_DGRAM, 0);
  len = loopback6(&sin6, UDP_PORT);
  check(bind(b, (struct sockaddr *)&sin6, len) == 0, "a datagram socket bound");
  check(has_socket(FNU_NET_UDP, UDP_PORT, "BOUND"), "network table shows IPv6 UDP");
  check(sendto(a, "datagram6", 9, 0, (struct sockaddr *)&sin6, len) == 9, "sent to it");
  check(recv(b, buf, sizeof(buf), 0) == 9 && memcmp(buf, "datagram6", 9) == 0,
        "and it arrived");
  close(a);
  close(b);
}

static void resolve_addresses(void) {
  union fnu_sockaddr to;
  struct in6_addr loop = IN6ADDR_LOOPBACK_INIT;
  uint8 v4[4];

  check(fnu_sockaddr_init(&to, AF_INET6, "localhost", TCP_PORT, 1000) == 0 &&
            to.v6.sin6_family == AF_INET6 && to.v6.sin6_port == htons(TCP_PORT) &&
            memcmp(&to.v6.sin6_addr, &loop, sizeof(loop)) == 0,
        "localhost resolves to IPv6 loopback");
  check(fnu_resolve("localhost", v4, 1000) == 0 &&
            memcmp(v4, "\177\0\0\1", sizeof(v4)) == 0,
        "localhost still resolves to IPv4 loopback");
  check(fnu_sockaddr_init(&to, AF_INET6, "fe80::abcd%7", UDP_PORT, 1000) == 0 &&
            to.v6.sin6_scope_id == 7 && to.v6.sin6_addr.s6_addr[14] == 0xab &&
            to.v6.sin6_addr.s6_addr[15] == 0xcd,
        "link-local scope and address");
  check(fnu_sockaddr_init(&to, AF_INET6, "fe80::1%256", 0, 1000) < 0 &&
            fnu_sockaddr_init(&to, AF_INET6, "fe80::1%", 0, 1000) < 0 &&
            inet_pton(AF_INET6, "1:2:3:4:5:6:7:8:", &loop) == 0,
        "invalid scope and trailing colon refused");
}

int main(void) {
  signal(SIGPIPE, SIG_IGN);
  text();
  resolve_addresses();
  stream();
  dgram();
  printf("inet6test: %s\n", bad ? "FAILED" : "ok");
  return bad;
}
