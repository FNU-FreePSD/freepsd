#ifndef FNU_INSTALLER_H
#define FNU_INSTALLER_H

#include <fnu/sys.h>
#include <fnu/crypt.h>

struct disk {
  char path[128];
  struct fnu_diskstatus status;
};

struct settings {
  char hostname[64];
  char hash[CRYPT_HASH_MAX];
  char interface[sizeof(((struct fnu_ifinfo *)0)->name)];
  char ip[4][16];
};

int screen_open(void);
void screen_close(void);
int select_item(const char *title, const char *question, const char **items, int count);
int field(const char *title, const char *label, char *value, size_t size, int hidden);
int ipv4_form(char values[4][16]);
void message(const char *title, const char *text);
void progress(const char *text, int percent);

int disks(struct disk *source, struct disk **targets);
int deploy(const struct disk *source, const struct disk *target, const struct settings *cfg);

#endif
