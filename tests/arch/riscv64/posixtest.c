#include <sys/mman.h>
#include <sys/param.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failed;
static void check(int ok, const char *what) {
  write(1, what, strlen(what));
  write(1, ok ? ": ok\n" : ": FAILED\n", ok ? 5 : 9);
  failed |= !ok;
}

int main(int argc, char **argv, char **envp) {
  char *home = getenv("HOME");
  check(home && !strcmp(home, "/") && environ == envp && argv[argc] == NULL,
        "process environment");
  if (argc > 1)
    check(argc == 3 && !strcmp(argv[1], "one") && !strcmp(argv[2], "two"),
          "exec arguments");
  check(getpid() > 1 && getppid() == 1, "process IDs");
  check(open("/no/such/file", O_RDONLY) == -1 && errno == ENOENT, "libc errno");
  const size_t size = 3 * 1024 * 1024;
  char *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
  check(p != MAP_FAILED, "large anonymous mapping");
  if (p != MAP_FAILED) {
    char *cross = p + PAGE_SIZE - 4;
    int fd = open("/etc/profile", O_RDONLY);
    check(fd >= 0 && read(fd, cross, 16) == 16 && close(fd) == 0,
          "read across a page boundary");
    check(p[size - 1] == 0 && mprotect(p, PAGE_SIZE, PROT_NONE) == 0 &&
          write(1, p, 1) == -1 && errno == EFAULT &&
          mprotect(p, PAGE_SIZE, PROT_READ) == 0, "page protection");
    check(munmap(p, size) == 0 && write(1, p, 1) == -1 && errno == EFAULT,
          "unmap");
  }
  check(!failed, "posixtest");
  return failed;
}
