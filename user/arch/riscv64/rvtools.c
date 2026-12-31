// Small native utilities for the bootstrap image. Each link supplies argv[0].
#include "inc/fnu.h"
#include "inc/product.h"
#include "inc/string.h"
#include <abi/param.h>

static void out(const char *s) {
  struct fnu_segment seg = {(void *)s, strlen(s)};
  if (fnu_write(1, &seg, 1, FNU_IO_HERE) < 0)
    fnu_exit(1);
}

static void number(uint64_t n) {
  char buf[21], *p = buf + sizeof(buf);
  *--p = 0;
  do {
    *--p = '0' + n % 10;
    n /= 10;
  } while (n);
  out(p);
}

static int list(const char *path) {
  int fd = fnu_open(FNU_FD_CWD, path, FNU_OPEN_READ | FNU_OPEN_DIRONLY, 0);
  if (fd < 0)
    return 1;
  char buf[2048] __attribute__((aligned(8)));
  long n;
  while ((n = fnu_readdir(fd, buf, sizeof(buf), 0)) > 0) {
    for (long i = 0; i < n;) {
      struct fnu_dirent *d = (void *)(buf + i);
      if (!d->reclen || d->reclen > n - i)
        return 1;
      if (d->name[0] != '.') {
        out(d->name);
        out("\n");
      }
      i += d->reclen;
    }
  }
  return n < 0 || fnu_close(fd);
}

static int processes(void) {
  static struct fnu_procinfo rows[128];
  int n = fnu_procinfo(rows, 128);
  if (n < 0)
    return 1;
  out("PID\tPPID\tRSS(KiB)\tCOMMAND\n");
  for (int i = 0; i < n; i++) {
    number(rows[i].pid);
    out("\t");
    number(rows[i].ppid);
    out("\t");
    number(rows[i].rss);
    out("\t");
    out(rows[i].name);
    out("\n");
  }
  return 0;
}

static int sysinfo(void) {
  struct fnu_info info;
  int cpus;
  uint64_t len = sizeof(cpus);
  if (fnu_info(&info) || fnu_sysctl("hw.ncpu", &cpus, &len, 0, 0))
    return 1;
  out("CPUs: ");
  number(cpus);
  out("\nFree RAM (KiB): ");
  number(info.free_ram >> 10);
  out("\nProcesses: ");
  number(info.nprocs);
  out("\n");
  return 0;
}

static int cat(const char *path) {
  int fd = path ? fnu_open(FNU_FD_CWD, path, FNU_OPEN_READ, 0) : 0;
  char buf[4096];
  if (fd < 0)
    return 1;
  for (;;) {
    struct fnu_segment seg = {buf, sizeof(buf)};
    long n = fnu_read(fd, &seg, 1, FNU_IO_HERE);
    if (n <= 0)
      return n < 0;
    for (long done = 0; done < n;) {
      struct fnu_segment part = {buf + done, n - done};
      long written = fnu_write(1, &part, 1, FNU_IO_HERE);
      if (written <= 0)
        return 1;
      done += written;
    }
  }
}

static int command(const char *name, int argc, char **argv) {
  if (!strcmp(name, "cat") && argc <= 2)
    return cat(argv[1]);
  if (!strcmp(name, "echo")) {
    for (int i = 1; i < argc; i++) {
      if (i > 1)
        out(" ");
      out(argv[i]);
    }
    out("\n");
    return 0;
  }
  if (!strcmp(name, "ls") && argc <= 2)
    return list(argc == 1 ? "." : argv[1]);
  if (argc == 2) {
    if (!strcmp(name, "mkdir"))
      return fnu_make(FNU_FD_CWD, argv[1], FNU_TYPE_DIR, 0755, 0);
    if (!strcmp(name, "rm"))
      return fnu_remove(FNU_FD_CWD, argv[1], 0);
    if (!strcmp(name, "rmdir"))
      return fnu_remove(FNU_FD_CWD, argv[1], FNU_REMOVE_DIR);
  }
  if (argc != 1)
    return 1;
  if (!strcmp(name, "pwd")) {
    char path[1024];
    if (fnu_pathof(FNU_FD_CWD, 0, path, sizeof(path)))
      return 1;
    out(path);
    out("\n");
    return 0;
  }
  if (!strcmp(name, "ps"))
    return processes();
  if (!strcmp(name, "sysinfo"))
    return sysinfo();
  if (!strcmp(name, "uname")) {
    out(FNU_PRODUCT_NAME " " FNU_PRODUCT_VERSION " " FNU_ARCH_NAME "\n");
    return 0;
  }
  return 1;
}

void fnu_main(int argc, char **argv) {
  if (!argc)
    fnu_exit(1);
  const char *name = argv[0];
  for (const char *p = name; *p; p++)
    if (*p == '/')
      name = p + 1;
  if (command(name, argc, argv)) {
    out(name);
    out(": invalid arguments or operation failed\n");
    fnu_exit(1);
  }
}
