// inet_pton(3): text to a binary address, IPv4 or IPv6
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fnu/sys.h>

const struct in6_addr in6addr_any = IN6ADDR_ANY_INIT;
const struct in6_addr in6addr_loopback = IN6ADDR_LOOPBACK_INIT;

int inet_pton(int family, const char *text, void *out) {
  if (text == 0 || out == 0) {
    errno = EINVAL;
    return -1;
  }
  switch (family) {
  case AF_INET: return fnu_addr_parse(text, out) == 0;
  case AF_INET6: return fnu_addr6_parse(text, out) == 0;
  default:
    errno = EAFNOSUPPORT;
    return -1;
  }
}
