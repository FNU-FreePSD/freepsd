#define FNU_ABI_MANUAL \
    "OpenProninx uses a 64-bit system call convention via the ecall instruction.\n\n" \
    "Calling convention:\n" \
    "  * Syscall number: a7\n" \
    "  * Arguments: a0, a1, a2, a3, a4, a5\n" \
    "  * Return value: a0 (negative FNU error on failure)\n\n"
