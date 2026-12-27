#ifndef _FNU_NET_H_
#define _FNU_NET_H_

#include <netinet/in.h>

union fnu_sockaddr {
  struct sockaddr sa;
  struct sockaddr_in v4;
  struct sockaddr_in6 v6;
};

// A null host selects the wildcard address. Returns a native FNU error.
int fnu_sockaddr_init(union fnu_sockaddr *, int family, const char *host,
                      int port, int ms);

#endif
