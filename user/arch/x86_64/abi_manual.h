#define FNU_ABI_MANUAL \
    "OpenProninx uses a 64-bit system call convention via software interrupt 'int $0x30'.\n\n" \
    "Calling convention:\n" \
    "  * Syscall number: RAX\n" \
    "  * Arguments: RDI, RSI, RDX, RCX, R8, R9\n" \
    "  * Return value: RAX (carry set for errors)\n\n"
