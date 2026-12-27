#include <arpa/inet.h>
#include <fnu/net.h>
#include <fnu/sys.h>
#include <string.h>

int fnu_sockaddr_init(union fnu_sockaddr *to, int family, const char *host,
                      int port, int ms) {
  memset(to, 0, sizeof(*to));
  if (port < 0 || port > 65535)
    return -FNU_ERR_INVALID;
  if (family == AF_INET6) {
    to->v6.sin6_len = sizeof(to->v6);
    to->v6.sin6_family = family;
    to->v6.sin6_port = htons(port);
    if (host)
      return fnu_resolve6(host, to->v6.sin6_addr.s6_addr,
                          &to->v6.sin6_scope_id, ms);
  } else if (family == AF_INET) {
    to->v4.sin_len = sizeof(to->v4);
    to->v4.sin_family = family;
    to->v4.sin_port = htons(port);
    if (host)
      return fnu_resolve(host, (uint8 *)&to->v4.sin_addr, ms);
  } else
    return -FNU_ERR_INVALID;
  return 0;
}
