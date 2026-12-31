#ifndef FREEPSD_MACHINE_TRACE_H
#define FREEPSD_MACHINE_TRACE_H

#include <stdio.h>
#include <sys/ptrace.h>

static inline uintptr_t trace_pc(const struct fnu_regs *r) { return r->rip; }
static inline int trace_callno(const struct fnu_regs *r) { return (int)r->rax; }
static inline long trace_result(const struct fnu_regs *r) { return (long)r->rax; }

static inline void trace_watch(struct fnu_dbregs *db, uint64_t address) {
  db->dr[0] = address;
  db->dr[7] = 0x1 | (0x3 << 16) | (0x3 << 18);
}

static inline void trace_print_step(int i, const struct fnu_regs *r, int64_t word) {
  printf("%d: rip %llx  rsp %llx  rax %llx  [rip] %llx\n", i, r->rip, r->rsp,
         r->rax, word);
}

static inline void trace_print_call(pid_t pid, const struct fnu_regs *r,
                                    const char *name) {
  if (name)
    printf("trace: %d %s", pid, name);
  else
    printf("trace: %d syscall %ld", pid, (long)r->rax);
  printf("(%llx, %llx, %llx)", r->rdi, r->rsi, r->rdx);
}

static inline void trace_print_watch(pid_t pid, uint64_t bp, const struct fnu_regs *r,
                                     const struct fnu_dbregs *db) {
  printf("trace: %d touched %llx at rip %llx (dr6 %llx)\n", pid, bp, r->rip, db->dr[6]);
}

#endif
