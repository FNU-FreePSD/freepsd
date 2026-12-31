#pragma once
static inline unsigned cpu_entropy_sources(void) { return 0; }
static inline int cpu_entropy_word(unsigned sources, uint64_t *word) {
  (void)sources;
  (void)word;
  return 0;
}
