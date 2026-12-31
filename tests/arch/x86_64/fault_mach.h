static inline void test_invalid_opcode(void) { __asm volatile("ud2"); }
static inline void test_breakpoint(void) { __asm volatile("int3"); }
