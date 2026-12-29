#include "installer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int hostname(struct settings *cfg) {
  while (field("System name", "Hostname for this computer", cfg->hostname,
               sizeof(cfg->hostname), 0) == 0) {
    size_t n = strlen(cfg->hostname);
    if (n && cfg->hostname[0] != '-' && cfg->hostname[n - 1] != '-' &&
        strspn(cfg->hostname, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") == n)
      return 0;
    message("Invalid hostname", "Use letters, numbers and internal hyphens.");
  }
  return -1;
}

static int password(struct settings *cfg) {
  char pass[73] = {0}, confirm[73] = {0}, pref[16];
  int rc = -1;
  for (;;) {
    if (field("Root password", "Choose a password of at least eight characters.",
              pass, sizeof(pass), 1) < 0 ||
        field("Root password", "Enter the same password again.", confirm, sizeof(confirm), 1) < 0)
      break;
    if (strlen(pass) >= CRYPT_PASSWORD_MIN && !strcmp(pass, confirm)) {
      snprintf(pref, sizeof(pref), "bcrypt,%d", CRYPT_COST);
      rc = crypt_newhash(pass, pref, cfg->hash, sizeof(cfg->hash));
      break;
    }
    message("Root password", "Passwords must match and meet the minimum length.");
    explicit_bzero(pass, sizeof(pass));
    explicit_bzero(confirm, sizeof(confirm));
  }
  explicit_bzero(pass, sizeof(pass));
  explicit_bzero(confirm, sizeof(confirm));
  return rc;
}

static int network(struct settings *cfg) {
  struct fnu_ifinfo *ifs;
  int n = fnu_interfaces(&ifs);
  if (n < 0) {
    message("Network interface", "Cannot list network interfaces. Try Easy install.");
    return -1;
  }
  if (n == 0) {
    fnu_table_free(ifs);
    message("Network interface", "No network card found. Installation can continue.");
    return 0;
  }
  const char **names = calloc(n, sizeof(*names));
  if (!names) {
    fnu_table_free(ifs);
    return -1;
  }
  for (int i = 0; i < n; i++)
    names[i] = ifs[i].name;
  int index = select_item("Network interface", "Select an interface for IPv4.", names, n);
  free(names);
  if (index < 0) {
    fnu_table_free(ifs);
    return -1;
  }
  const char *modes[] = {"Automatic configuration (DHCP)", "Static IPv4"};
  int mode = select_item("Network configuration", ifs[index].name, modes, 2);
  if (mode == 1)
    strlcpy(cfg->interface, ifs[index].name, sizeof(cfg->interface));
  fnu_table_free(ifs);
  if (mode != 1)
    return mode;
  return ipv4_form(cfg->ip);
}

static int install(int custom_network) {
  struct disk src, *targets;
  struct settings cfg = {0};
  int count = disks(&src, &targets), rc = -1;
  if (count <= 0) {
    message("Disk selection", count < 0 ? "Boot media unavailable. Use the installer image."
                                       : "No available disk large enough for this image.");
    free(targets);
    return -1;
  }
  const char **items = calloc(count, sizeof(*items));
  char (*labels)[128] = calloc(count, sizeof(*labels));
  if (!items || !labels)
    goto done;
  for (int i = 0; i < count; i++) {
    struct fnu_diskinfo *info = &targets[i].status.info;
    snprintf(labels[i], sizeof(labels[i]), "%-12s %8lu MiB   %s", targets[i].path,
             (ulong)(info->sectors / 2048), info->model);
    for (char *p = labels[i]; *p; p++)
      if (*p < 32 || *p >= 127)
        *p = '?';
    items[i] = labels[i];
  }
  int choice = select_item("Disk selection", "Select the whole disk to install on.", items, count);
  if (choice < 0 || hostname(&cfg) || password(&cfg))
    goto done;
  if (custom_network && network(&cfg))
    goto done;
  char warning[160];
  snprintf(warning, sizeof(warning), "All data on %s will be lost. Continue?", targets[choice].path);
  const char *actions[] = {"Go back", "Erase the disk and install OpenProninx"};
  if (select_item("Confirm installation", warning, actions, 2) != 1)
    goto done;
  progress("Preparing the disk", 0);
  rc = deploy(&src, &targets[choice], &cfg);
  if (rc < 0)
    message("Installation failed", "The target may be incomplete. Check the disk before retrying.");
done:
  explicit_bzero(&cfg, sizeof(cfg));
  free(labels);
  free(items);
  free(targets);
  return rc;
}

int main(void) {
  if (geteuid() != 0 || screen_open() < 0)
    return 1;
  int result = 1;
  const char *actions[] = {"Start installation", "Exit to shell", "Reboot"};
  const char *modes[] = {"Easy install (automatic network)", "Custom install (network settings)"};
  for (;;) {
    int selected = select_item("Welcome", "Choose an action.", actions, 3);
    if (selected < 0)
      continue;
    if (selected == 0) {
      int mode = select_item("Installation mode", "Easy install works even without a network connection.",
                             modes, 2);
      if (mode < 0 || install(mode == 1) < 0)
        continue;
      const char *finish[] = {"Reboot", "Power off"};
      result = select_item("Installation complete", "Remove the installer media before booting the new disk.",
                           finish, 2) == 0 ? 0 : 1;
      break;
    }
    if (selected == 1) {
      screen_close();
      setenv("PATH", "/usr/bin:/bin", 1);
      execl("/usr/bin/sh", "sh", (char *)0);
      return 1;
    }
    result = 0;
    break;
  }
  screen_close();
  return result;
}
