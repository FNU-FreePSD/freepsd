#include <abi/elf.h>
#include <stddef.h>

static int64_t patch_marker(int64_t word) {
  (void)word;
  /* addi a0, zero, 0x77 followed by ret (jalr zero, 0(ra)). */
  return (int64_t)0x0000806707700513ULL;
}

static uint64_t bad_pc;

static void forge(int sig, siginfo_t *si, void *ctx) {
  struct fnu_sigcontext *sc = ctx;

  (void)sig;
  (void)si;
  if (bad_pc != 0)
    sc->regs.pc = bad_pc;
}

static int forged_return(uint64_t pc) {
  struct sigaction sa;
  int status;
  pid_t pid = fork();

  if (pid == 0) {
    bad_pc = pc;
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
  check(forged_return(0x40000000UL), "a pc above the user top from a handler kills");
  check(forged_return(2), "a misaligned pc from a handler kills");
}

static void check_image_headers(void) {
  uint64_t entry = 0x80000000UL;
  uint16_t machine = 0;
  unsigned char other_class = 1, other_order = 2;

  reject_header(offsetof(struct elfhdr, entry), &entry, sizeof(entry), "entry above the user top");
  reject_header(offsetof(struct elfhdr, machine), &machine, sizeof(machine), "wrong ELF machine");
  reject_header(offsetof(struct elfhdr, elf[0]), &other_class, 1, "wrong ELF class");
  reject_header(offsetof(struct elfhdr, elf[1]), &other_order, 1, "wrong ELF byte order");
}
