// Run the two phases in separate boots to exclude reads from the buffer cache.
#include "inc/fnu.h"
#include "inc/string.h"

static unsigned char chunk[8191];

static int transfer(const char *path, int create, uint32_t state) {
  int flags = create ? FNU_OPEN_CREATE | FNU_OPEN_NEW | FNU_OPEN_WRITE : FNU_OPEN_READ;
  int fd = fnu_open(FNU_FD_CWD, path, flags, 0600);
  if (fd < 0)
    return 1;
  struct fnu_segment seg = {chunk, sizeof(chunk)};
  for (int n = 0; n < 65; n++) {
    if (!create && fnu_read(fd, &seg, 1, FNU_IO_HERE) != (long)sizeof(chunk))
      return 1;
    for (size_t i = 0; i < sizeof(chunk); i++) {
      state = state * 1664525u + 1013904223u;
      if (create)
        chunk[i] = state >> 24;
      else if (chunk[i] != state >> 24)
        return 1;
    }
    if (create && fnu_write(fd, &seg, 1, FNU_IO_HERE) != (long)sizeof(chunk))
      return 1;
  }
  if (create ? fnu_flush(fd) : fnu_read(fd, &seg, 1, FNU_IO_HERE))
    return 1;
  return fnu_close(fd) != 0;
}

void fnu_main(int argc, char **argv) {
  if (argc != 4 || (strcmp(argv[1], "create") && strcmp(argv[1], "verify")))
    fnu_exit(2);
  int create = !strcmp(argv[1], "create");
  int child = fnu_fork();
  if (child < 0)
    fnu_exit(1);
  if (!child)
    fnu_exit(transfer(argv[3], create, 2));
  int error = transfer(argv[2], create, 1);
  struct fnu_exitinfo ei;
  if (fnu_wait(child, &ei, 0) != child || ei.reason != FNU_EXIT_NORMAL ||
      ei.status || error)
    fnu_exit(1);
  char *msg = create ? "disk create: ok\n" : "disk verify: ok\n";
  struct fnu_segment seg = {msg, strlen(msg)};
  fnu_write(1, &seg, 1, FNU_IO_HERE);
}
