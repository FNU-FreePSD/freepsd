#include <arpa/inet.h>
#include <err.h>
#include <fnu/sys.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void address(const struct fnu_network_endpoint *ep, char *out, size_t size,
                    int with_port) {
  char text[INET6_ADDRSTRLEN + 12];
  int v6 = ep->family == FNU_NET_INET6;

  if (!ep->family || (with_port && !ep->port)) {
    strlcpy(out, "*", size);
    return;
  }
  if (!inet_ntop(v6 ? AF_INET6 : AF_INET, ep->address, text, sizeof(text)))
    err(1, "inet_ntop");
  if (ep->scope_id)
    snprintf(text + strlen(text), sizeof(text) - strlen(text), "%%%u", ep->scope_id);
  if (with_port)
    snprintf(out, size, v6 ? "[%s]:%u" : "%s:%u", text, ep->port);
  else
    strlcpy(out, text, size);
}

int main(int argc, char **argv) {
  struct fnu_netentry *table;
  int family = 0, neighbors = 0, listeners = 0, protocol = 0, ch;

  while ((ch = getopt(argc, argv, "46aNlntu")) != -1) {
    switch (ch) {
    case '4': family = FNU_NET_INET; break;
    case '6': family = FNU_NET_INET6; break;
    case 'a': listeners = 0; break;
    case 'l': listeners = 1; break;
    case 'N': neighbors = 1; break;
    case 'n': break;
    case 't': protocol = FNU_NET_TCP; break;
    case 'u': protocol = FNU_NET_UDP; break;
    default: goto usage;
    }
  }
  if (optind < argc && !strcmp(argv[optind], "neighbors")) {
    neighbors = 1;
    optind++;
  }
  if (optind != argc || (neighbors && (protocol || listeners)))
    goto usage;
  int count = fnu_netentries(&table);
  if (count < 0)
    errx(1, "nettable: %s", fnu_errstr(count));
  if (neighbors)
    printf("%-16s %-35s %-17s State\n", "Interface", "Address", "Link address");
  else
    printf("%-6s %-30s %-30s State\n", "Proto", "Local", "Remote");
  for (int i = 0; i < count; i++) {
    const struct fnu_netentry *row = &table[i];
    char local[80], remote[80];
    if (family && row->local.family != family)
      continue;
    if (neighbors) {
      if (row->kind != FNU_NET_NEIGHBOR)
        continue;
      address(&row->local, local, sizeof(local), 0);
      const uint8 *mac = row->lladdr;
      if (!strcmp(row->state, "INCOMPLETE"))
        strlcpy(remote, "-", sizeof(remote));
      else
        snprintf(remote, sizeof(remote), "%02x:%02x:%02x:%02x:%02x:%02x",
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
      printf("%-16s %-35s %-17s %s%s\n", row->interface, local, remote,
             row->state, row->router ? " router" : "");
      continue;
    }
    if (row->kind != FNU_NET_TCP && row->kind != FNU_NET_UDP)
      continue;
    if ((protocol && row->kind != protocol) ||
        (listeners && strcmp(row->state, "LISTEN") && strcmp(row->state, "BOUND")))
      continue;
    address(&row->local, local, sizeof(local), 1);
    address(&row->remote, remote, sizeof(remote), 1);
    printf("%s%-3d %-30s %-30s %s\n", row->kind == FNU_NET_TCP ? "tcp" : "udp",
           row->local.family == FNU_NET_INET6 ? 6 : 4, local, remote, row->state);
  }
  fnu_table_free(table);
  return 0;
usage:
  errx(1, "usage: netstat [-46alntu] | netstat [-46n] neighbors | netstat -N [-46n]");
}
