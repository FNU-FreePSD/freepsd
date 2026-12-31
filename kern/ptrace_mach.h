#ifndef FREEPSD_PTRACE_MACH_H
#define FREEPSD_PTRACE_MACH_H

#include "inc/types.h"

struct proc;
int ptrace_registers(struct proc *tracer, struct proc *target, int request, uintptr_t addr);
void ptrace_set_pc(struct proc *target, uintptr_t addr);
void ptrace_step(struct proc *target, int enable);
void ptrace_clear(struct proc *target);

#endif
