#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <fnu/sys.h>

static void usage(void) {
  dprintf(2, "usage: netconfig interface dhcp\n"
             "       netconfig interface address netmask gateway [dns]\n"
             "       netconfig interface inet6 auto\n"
             "       netconfig interface inet6 address/prefix [gateway|-] [dns]\n");
  exit(1);
}

static void configure6(int argc, char **argv) {
  struct fnu_ifconfig6 c = {0};
  strlcpy(c.name, argv[1], sizeof(c.name));
  if (argc == 4 && !strcmp(argv[3], "auto"))
    c.automatic = 1;
  else {
    if (argc < 4 || argc > 6)
      usage();
    char *slash = strchr(argv[3], '/'), *end;
    if (!slash || slash[1] < '0' || slash[1] > '9')
      usage();
    *slash = 0;
    long prefix = strtol(slash + 1, &end, 10);
    if (*end || prefix < 0 || prefix > 128 ||
        inet_pton(AF_INET6, argv[3], c.address) != 1 ||
        (argc > 4 && strcmp(argv[4], "-") && inet_pton(AF_INET6, argv[4], c.gateway) != 1) ||
        (argc > 5 && inet_pton(AF_INET6, argv[5], c.dns_server) != 1))
      usage();
    c.prefix = (uint8)prefix;
  }
  int result = fnu_netconfig6(&c);
  if (result < 0) {
    dprintf(2, "netconfig: %s: %s\n", c.name, fnu_errstr(result));
    exit(1);
  }
  printf("netconfig: %s inet6 %s\n", c.name, c.automatic ? "auto" : "configured");
}

int main(int argc, char **argv) {
  struct fnu_ifconfig config;

  memset(&config, 0, sizeof(config));
  if (argc < 3 || strlen(argv[1]) >= sizeof(config.name))
    usage();
  if (!strcmp(argv[2], "inet6")) {
    configure6(argc, argv);
    return 0;
  }
  strncpy(config.name, argv[1], sizeof(config.name) - 1);
  if (argc == 3 && strcmp(argv[2], "dhcp") == 0)
    config.dhcp = 1;
  else if ((argc == 5 || argc == 6) && fnu_addr_parse(argv[2], config.address) == 0 &&
           fnu_addr_parse(argv[3], config.netmask) == 0 &&
           fnu_addr_parse(argv[4], config.gateway) == 0 &&
           (argc == 5 || fnu_addr_parse(argv[5], config.dns_server) == 0))
    config.dhcp = 0;
  else
    usage();
  if (fnu_netconfig(&config) < 0) {
    dprintf(2, "netconfig: %s: refused, or no such interface\n", config.name);
    exit(1);
  }
  printf("netconfig: %s %s\n", config.name,
         config.dhcp ? "asks for a lease" : "configured");
  exit(0);
}
