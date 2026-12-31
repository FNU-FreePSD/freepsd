static inline void test_invalid_opcode(void) { __asm__ volatile("unimp"); }
static inline void test_breakpoint(void) { __asm__ volatile("ebreak"); }
