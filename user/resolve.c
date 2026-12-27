#include <arpa/inet.h>
#include <fnu/net.h>
#include <fnu/sys.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
  union fnu_sockaddr to;
  char text[INET6_ADDRSTRLEN];
  int first = 1, status = 0, family = AF_INET;

  if (argc > 1 && strcmp(argv[1], "-6") == 0) {
    family = AF_INET6;
    first++;
  }
  if (first == argc) {
    dprintf(2, "usage: resolve [-6] name ...\n");
    return 2;
  }
  for (int i = first; i < argc; i++) {
    int r = fnu_sockaddr_init(&to, family, argv[i], 0, 5000);
    if (r < 0) {
      dprintf(2, "resolve: %s: %s\n", argv[i], fnu_errstr(r));
      status = 1;
      continue;
    }
    const void *addr = family == AF_INET6 ? (void *)&to.v6.sin6_addr
                                         : (void *)&to.v4.sin_addr;
    if (!inet_ntop(family, addr, text, sizeof(text))) {
      status = 1;
      continue;
    }
    printf("%s %s", argv[i], text);
    if (family == AF_INET6 && to.v6.sin6_scope_id)
      printf("%%%u", to.v6.sin6_scope_id);
    printf("\n");
  }
  return status;
}
