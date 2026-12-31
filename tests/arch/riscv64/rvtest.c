#include "inc/fnu.h"
#include "inc/string.h"
#include <abi/param.h>

static volatile int shared = 17;
static int failed;

static void say(const char *s) {
  struct fnu_segment seg = {(void *)s, strlen(s)};
  fnu_write(1, &seg, 1, FNU_IO_HERE);
}

static void check(int ok, const char *name) {
  say(name);
  say(ok ? ": ok\n" : ": FAILED\n");
  failed |= !ok;
}

static uint64_t millis(void) {
  struct fnu_timespec t;
  if (fnu_gettime(&t, FNU_CLOCK_UPTIME))
    fnu_exit(1);
  return t.sec * 1000 + t.nsec / 1000000;
}

static int parallel(void) {
  int ncpu, children[16];
  uint64_t before[16][2], after[16][2], len = sizeof(ncpu);
  if (fnu_sysctl("hw.ncpu", &ncpu, &len, 0, 0) || ncpu < 1 || ncpu > 16)
    return 0;
  len = sizeof(before);
  if (fnu_sysctl("kern.cp_times", before, &len, 0, 0) ||
      len != ncpu * sizeof(before[0]))
    return 0;
  for (int i = 0; i < ncpu; i++) {
    children[i] = fnu_fork();
    if (children[i] < 0)
      return 0;
    if (!children[i]) {
      uint64_t start = millis();
      while (millis() - start < 200)
        for (volatile int j = 0; j < 10000; j++)
          ;
      fnu_exit(0);
    }
  }
  for (int i = 0; i < ncpu; i++) {
    struct fnu_exitinfo ei;
    if (fnu_wait(children[i], &ei, 0) != children[i] ||
        ei.reason != FNU_EXIT_NORMAL || ei.status)
      return 0;
  }
  if (fnu_sysctl("kern.cp_times", after, &len, 0, 0))
    return 0;
  int busy = 0;
  for (int i = 0; i < ncpu; i++)
    busy += after[i][0] > before[i][0];
  return busy >= (ncpu > 1 ? 2 : 1);
}

static int preempt(void) {
  struct fnu_timespec start, now;
  struct fnu_exitinfo ei;
  int pid = fnu_fork();
  if (pid < 0)
    return 0;
  if (!pid) {
    shared = 42;
    fnu_exit(37);
  }
  // Neither wait with NOHANG nor gettime yields the CPU.
  if (fnu_gettime(&start, FNU_CLOCK_UPTIME))
    return 0;
  do {
    int r = fnu_wait(pid, &ei, FNU_WAIT_NOHANG);
    if (r)
      return r == pid && ei.reason == FNU_EXIT_NORMAL && ei.status == 37 && shared == 17;
    if (fnu_gettime(&now, FNU_CLOCK_UPTIME))
      return 0;
  } while (now.sec - start.sec < 2);
  return 0;
}

static int fault(int execute) {
  struct fnu_exitinfo ei;
  int pid = fnu_fork();
  if (pid < 0)
    return 0;
  if (!pid) {
    if (execute) {
      // A valid RET on a non-executable stack must fault before execution.
      volatile uint32_t code = 0x00008067;
      ((void (*)(void))&code)();
    } else {
      *(volatile char *)(uintptr_t)fault = 0;
    }
    fnu_exit(1);
  }
  return fnu_wait(pid, &ei, 0) == pid && ei.reason == FNU_EXIT_KILLED &&
         ei.status == FNU_SIG_MEMORY;
}

static uint64_t available(void) {
  struct fnu_info info;
  return fnu_info(&info) == 0 ? info.free_ram : 0;
}

static int lazy_test(void) {
  const size_t page = 1UL << FNU_PAGE_SHIFT;
  const size_t len = 768 * page;
  const int rw = FNU_MEM_READ | FNU_MEM_WRITE;
  uint64_t before = available();
  long base = fnu_map(0, len, rw, FNU_MEM_PRIVATE | FNU_MEM_ANON, -1, 0);
  if (base < 0)
    return 0;
  char *data = (char *)base;
  data[0] = 17;
  data[page] = 23;
  uint64_t mapped = available();
  int child = fnu_fork();
  if (child == 0) {
    // A copy of the complete mapping would consume another 768 pages.
    if (available() + 64 * page < mapped)
      fnu_exit(1);
    data[0] = 42;
    if (fnu_protect(data + page, page, FNU_MEM_NONE) ||
        fnu_protect(data + page, page, rw))
      fnu_exit(2);
    data[page] = 99;
    // A kernel write across two demand-paged pages must also leave the parent intact.
    int fd = fnu_open(FNU_FD_CWD, "/etc/profile", FNU_OPEN_READ, 0);
    struct fnu_segment seg = {data + 3 * page - 8, 16};
    if (fd < 0 || fnu_read(fd, &seg, 1, FNU_IO_HERE) != 16 ||
        !data[3 * page - 8] || !data[3 * page])
      fnu_exit(3);
    fnu_close(fd);
    fnu_exit(0);
  }
  struct fnu_exitinfo ei;
  int ok = child > 0 && fnu_wait(child, &ei, 0) == child &&
           ei.reason == FNU_EXIT_NORMAL && !ei.status &&
           data[0] == 17 && data[page] == 23 &&
           !data[3 * page - 8] && !data[3 * page] &&
           before < mapped + len / 2;
  for (size_t i = 0; i < len; i += page)
    ((volatile char *)data)[i] = 1;
  uint64_t resident = available();
  ok = ok && resident + len / 2 < mapped;
  return fnu_unmap(data, len) == 0 && ok && available() >= resident + len - 4 * page;
}

static volatile char *protected_page;
static volatile int handled;

static void recover(int sig, struct fnu_siginfo *si, void *ctx) {
  (void)ctx;
  if (handled++ || sig != FNU_SIG_MEMORY || si->why != FNU_FAULT_ACCESS ||
      si->addr != (uintptr_t)protected_page ||
      fnu_protect((void *)protected_page, 1UL << FNU_PAGE_SHIFT,
                  FNU_MEM_READ | FNU_MEM_WRITE))
    fnu_exit(1);
}

static int resume_fault(void) {
  int child = fnu_fork();
  if (!child) {
    struct fnu_sigact action = {.handler = (uintptr_t)recover};
    long base = fnu_map(0, 1UL << FNU_PAGE_SHIFT, FNU_MEM_READ,
                        FNU_MEM_PRIVATE | FNU_MEM_ANON, -1, 0);
    if (base < 0 || fnu_sigact(FNU_SIG_MEMORY, &action, 0))
      fnu_exit(2);
    protected_page = (char *)base;
    *protected_page = 73;
    fnu_exit(handled != 1 || *protected_page != 73);
  }
  struct fnu_exitinfo ei;
  return child > 0 && fnu_wait(child, &ei, 0) == child &&
         ei.reason == FNU_EXIT_NORMAL && !ei.status;
}

static int file_mapping(void) {
  const size_t page = 1UL << FNU_PAGE_SHIFT;
  const int rw = FNU_MEM_READ | FNU_MEM_WRITE;
  const char *path = "/tmp/rvtest.map";
  int fd = fnu_open(FNU_FD_CWD, path, FNU_OPEN_CREATE | FNU_OPEN_READWRITE |
                    FNU_OPEN_NEW, 0600);
  char byte = 17;
  struct fnu_segment seg = {&byte, 1};
  if (fd < 0 || fnu_write(fd, &seg, 1, page - 1) != 1)
    return 0;
  long a = fnu_map(0, page, rw, FNU_MEM_SHARED, fd, 0);
  long b = fnu_map(0, page, rw, FNU_MEM_PRIVATE, fd, 0);
  if (a < 0 || b < 0)
    return 0;
  volatile char *view = (char *)a, *copy = (char *)b;
  if (view[page - 1] != 17 || copy[page - 1] != 17)
    return 0;
  copy[page - 1] = 29;
  int child = fnu_fork();
  if (!child) {
    if (view[page - 1] != 17)
      fnu_exit(1);
    view[page - 1] = 42;
    fnu_exit(fnu_memsync((void *)a, page, FNU_MEMSYNC_WAIT) != 0);
  }
  struct fnu_exitinfo ei;
  if (child < 0 || fnu_wait(child, &ei, 0) != child ||
      ei.reason != FNU_EXIT_NORMAL || ei.status ||
      view[page - 1] != 42 || copy[page - 1] != 29)
    return 0;
  return !fnu_unmap((void *)a, page) && !fnu_unmap((void *)b, page) &&
         !fnu_close(fd) && (fd = fnu_open(FNU_FD_CWD, path, FNU_OPEN_READ, 0)) >= 0 &&
         !fnu_remove(FNU_FD_CWD, path, 0) &&
         fnu_read(fd, &seg, 1, page - 1) == 1 && byte == 42 && !fnu_close(fd);
}

static int exec_rollback(void) {
  char *bad[] = {(char *)(uintptr_t)-1, 0};
  uint64_t before = 0;
  // Warm up kernel caches, then check for sustained page loss. Other
  // CPUs can allocate and free pages while these calls run.
  for (int i = 0; i < 72; i++) {
    if (i == 8)
      before = available();
    if (fnu_exec("/usr/bin/true", bad, 0) != -FNU_ERR_FAULT)
      return 0;
  }
  // kheap_free queues pages for the reclaimer, which must complete
  // a remote TLB shootdown before returning them to the free pool.
  struct fnu_timespec delay = {.nsec = 10000000};
  for (int i = 0; i < 50; i++) {
    if (before && available() >= before)
      return 1;
    fnu_sleep(&delay, 0);
  }
  return 0;
}

static int exit_status(const char *path, int expected) {
  int child = fnu_fork();
  if (!child) {
    fnu_exec(path, 0, 0);
    fnu_exit(127);
  }
  struct fnu_exitinfo ei;
  return child > 0 && fnu_wait(child, &ei, 0) == child &&
         ei.reason == FNU_EXIT_NORMAL && ei.status == expected;
}

void fnu_main(void) {
  check(lazy_test(), "demand paging and page reclamation");
  check(file_mapping(), "UFS2 shared and private mappings");
  check(exec_rollback(), "exec argument rollback");
  check(exit_status("/usr/bin/true", 0) && exit_status("/usr/bin/false", 1),
        "main return status");
  check(parallel(), "per-CPU timer accounting under load");
  check(preempt(), "timer preemption and fork isolation");
  check(resume_fault(), "resume after protection fault");
  check(fault(0), "read-only text");
  check(fault(1), "non-executable stack");
  struct fnu_segment bad = {(void *)(uintptr_t)-8, 16};
  check(fnu_write(1, &bad, 1, FNU_IO_HERE) == -FNU_ERR_FAULT, "invalid user range");
  check(fnu_exec("/etc/profile", 0, 0) == -FNU_ERR_DENIED, "failed exec preserves caller");
  say(failed ? "rvtest: FAILED\n" : "rvtest: ok\n");
  fnu_exit(failed);
}
