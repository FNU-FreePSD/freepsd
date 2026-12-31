#ifndef FREEPSD_SIGNAL_FRAME_H
#define FREEPSD_SIGNAL_FRAME_H

#include "inc/signal.h"

struct proc;
struct trapframe;
int sendsig(struct proc *, struct trapframe *, const struct fnu_sigact *, int,
            const struct fnu_siginfo *, uint64_t);
void sig_restart_call(struct proc *, struct trapframe *, int);

#endif
