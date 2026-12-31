#ifndef FREEPSD_TRAP_DISPATCH_H
#define FREEPSD_TRAP_DISPATCH_H

struct trapframe;
void trap_syscall(struct trapframe *frame);
void trap_return(struct trapframe *frame, int user, int interruptible);

#endif
