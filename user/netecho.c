
#include <arpa/inet.h>
#include <err.h>
#include <fnu/sys.h>
#include <fnu/net.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int udp, family = AF_INET;

static void usage(void) {
  dprintf(2, "usage: netecho [-6] [-u] port [address message]\n");
  exit(1);
}

static int port_of(const char *text) {
  char *end;
  long v = strtol(text, &end, 10);

  return *text == 0 || *end != 0 || v <= 0 || v > 65535 ? -1 : (int)v;
}

static int client(const char *host, int port, const char *text) {
  union fnu_sockaddr to, from;
  socklen_t fromlen = sizeof(from);
  int r;
  char reply[256];
  int s, n, len = (int)strlen(text);

  if (strchr(host, ':'))
    family = AF_INET6;
  if ((r = fnu_sockaddr_init(&to, family, host, port, 5000)) < 0)
    errx(1, "%s: %s", host, fnu_errstr(r));
  if ((s = socket(family, udp ? SOCK_DGRAM : SOCK_STREAM, 0)) < 0)
    err(1, "socket");
  if (!udp && connect(s, &to.sa, to.sa.sa_len) < 0)
    err(1, "%s:%d", host, port);
  if (sendto(s, text, (size_t)len, 0, udp ? &to.sa : 0,
             udp ? to.sa.sa_len : 0) != len)
    err(1, "send");
  if (fnu_waitread(s, 3000) < 0 ||
      (n = (int)recvfrom(s, reply, sizeof(reply), 0, &from.sa,
                         &fromlen)) <= 0)
    errx(1, "no reply");
  printf("reply: %.*s\n", n, reply);
  close(s);
  return 0;
}

static int server(int port) {
  union fnu_sockaddr me, from;
  socklen_t fromlen;
  char buf[256];
  int s, c, n;

  if (fnu_sockaddr_init(&me, family, 0, port, 0) < 0)
    usage();
  if ((s = socket(family, udp ? SOCK_DGRAM : SOCK_STREAM, 0)) < 0 ||
      bind(s, &me.sa, me.sa.sa_len) < 0 ||
      (!udp && listen(s, 5) < 0))
    err(1, "port %d", port);
  printf("netecho: listening on %s %d\n", udp ? "UDP" : "TCP", port);
  for (;;) {
    fromlen = sizeof(from);
    if (udp) {
      if ((n = (int)recvfrom(s, buf, sizeof(buf), 0, &from.sa,
                             &fromlen)) > 0)
        sendto(s, buf, (size_t)n, 0, &from.sa, fromlen);
      continue;
    }
    if ((c = accept(s, &from.sa, &fromlen)) < 0)
      continue;
    if (family == AF_INET6) {
      char addr[INET6_ADDRSTRLEN];
      if (inet_ntop(family, &from.v6.sin6_addr, addr, sizeof(addr)))
        printf("netecho: [%s]:%d\n", addr, ntohs(from.v6.sin6_port));
    } else
      printf("netecho: %s:%d\n", inet_ntoa(from.v4.sin_addr), ntohs(from.v4.sin_port));
    while ((n = (int)recv(c, buf, sizeof(buf), 0)) > 0)
      if (send(c, buf, (size_t)n, 0) != n)
        break;
    close(c);
  }
}

int main(int argc, char **argv) {
  int ch, port;

  while ((ch = getopt(argc, argv, "6u")) != -1) {
    if (ch == '6')
      family = AF_INET6;
    else if (ch == 'u')
      udp = 1;
    else
      usage();
  }
  argc -= optind;
  argv += optind;
  if ((argc != 1 && argc != 3) || (port = port_of(argv[0])) < 0)
    usage();
  exit(argc == 3 ? client(argv[1], port, argv[2]) : server(port));
}
