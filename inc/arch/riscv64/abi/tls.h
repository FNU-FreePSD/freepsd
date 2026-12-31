#pragma once
static inline void *fnu_thread_self(void) {
  void *self;
  __asm__ volatile("mv %0, tp" : "=r"(self));
  return self;
}
