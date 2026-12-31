#ifndef FREEPSD_CONTEXT_H
#define FREEPSD_CONTEXT_H

#include "inc/types.h"

struct proc;
struct cpu_info;

void context_entry(struct proc *p, void (*entry)(void));
void context_stack(struct proc *p, void (*entry)(void));
void context_init_user(struct proc *p, void (*entry)(void));
void context_fork(struct proc *np, struct proc *parent);
struct fnu_thread_start;
void context_clean(struct proc *p);
int context_set_tcb(struct proc *p, uintptr_t tcb);
int context_thread_stack(pte_t *pgdir, const struct fnu_thread_start *st,
                         uintptr_t *sp);
void context_thread(struct proc *p, struct proc *parent,
                    const struct fnu_thread_start *st, uintptr_t sp);
int context_exec_stack(struct proc *p, int argc, uintptr_t argv, uintptr_t envp,
                       uintptr_t *sp);
void context_exec(struct proc *p, uintptr_t entry, uintptr_t sp);
void context_clear_step(struct proc *p);
void context_activate(struct proc *p);
void context_restore(struct cpu_info *c, struct proc *p);
void context_deactivate(struct proc *p);
void cpu_notify(struct cpu_info *c);

void cpu_topology_init(void);
int cpu_same_core(const struct cpu_info *a, const struct cpu_info *b);

#endif
