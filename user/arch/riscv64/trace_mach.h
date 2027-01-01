#ifndef FREEPSD_MACHINE_TRACE_H
#define FREEPSD_MACHINE_TRACE_H

#include <stdio.h>
#include <sys/ptrace.h>

static inline uintptr_t trace_pc(const struct fnu_regs *r) { return r->pc; }
static inline int trace_callno(const struct fnu_regs *r) { return (int)r->x[17]; }
static inline long trace_result(const struct fnu_regs *r) { return (long)r->x[10]; }

static inline void trace_watch(struct fnu_dbregs *db, uint64_t address) {
  db->dr[0] = address;
  db->dr[1] = FNU_DB_STORE;
}

static inline void trace_print_step(int i, const struct fnu_regs *r, int64_t word) {
  printf("%d: pc %llx  sp %llx  a0 %llx  [pc] %llx\n", i,
         (unsigned long long)r->pc, (unsigned long long)r->x[2],
         (unsigned long long)r->x[10], (unsigned long long)word);
}

static inline void trace_print_call(pid_t pid, const struct fnu_regs *r,
                                    const char *name) {
  if (name)
    printf("trace: %d %s", pid, name);
  else
    printf("trace: %d syscall %ld", pid, (long)r->x[17]);
  printf("(%llx, %llx, %llx)", (unsigned long long)r->x[10],
         (unsigned long long)r->x[11], (unsigned long long)r->x[12]);
}

static inline void trace_print_watch(pid_t pid, uint64_t bp, const struct fnu_regs *r,
                                     const struct fnu_dbregs *db) {
  (void)db;
  printf("trace: %d touched %llx at pc %llx\n", pid,
         (unsigned long long)bp, (unsigned long long)r->pc);
}

#endif
