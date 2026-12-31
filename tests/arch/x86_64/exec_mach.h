#include <abi/elf.h>
#include <stddef.h>

static int64_t patch_marker(int64_t word) {
  // mov $0x77, %eax followed by ret
  return (word & ~(int64_t)0xffffffffffff) | 0xc300000077b8;
}

static uint64_t bad_rip, bad_cs;

static void forge(int sig, siginfo_t *si, void *ctx) {
  struct fnu_sigcontext *sc = ctx;

  (void)sig;
  (void)si;
  if (bad_rip != 0)
    sc->rip = bad_rip;
  if (bad_cs != 0)
    sc->cs = (uint16_t)bad_cs;
}

static int forged_return(uint64_t rip, uint64_t cs) {
  struct sigaction sa;
  int status;
  pid_t pid = fork();

  if (pid == 0) {
    bad_rip = rip;
    bad_cs = cs;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = forge;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGUSR1, &sa, 0);
    raise(SIGUSR1);
    _exit(0);
  }
  if (pid < 0 || waitpid(pid, &status, 0) != pid)
    return 0;
  return WIFSIGNALED(status);
}

static void check_signal_return(void) {
  check(forged_return(0x8000000000000000ull, 0), "a non-canonical rip from a handler kills");
  check(forged_return(0, 0x0b), "a kernel cs from a handler kills");
}

static void check_image_headers(void) {
  uint64_t entry = 0x8000000000000000ull;
  uint16_t machine = 0;
  unsigned char other_class = 1, other_order = 2;

  reject_header(offsetof(struct elfhdr, entry), &entry, sizeof(entry), "non-canonical entry");
  reject_header(offsetof(struct elfhdr, machine), &machine, sizeof(machine), "wrong ELF machine");
  reject_header(offsetof(struct elfhdr, elf[0]), &other_class, 1, "wrong ELF class");
  reject_header(offsetof(struct elfhdr, elf[1]), &other_order, 1, "wrong ELF byte order");
}
