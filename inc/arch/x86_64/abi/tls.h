#ifndef FREEPSD_ABI_TLS_H
#define FREEPSD_ABI_TLS_H

static inline void *fnu_thread_self(void) {
  void *self;
  __asm__ volatile("movq %%fs:0, %0" : "=r"(self));
  return self;
}

#endif
