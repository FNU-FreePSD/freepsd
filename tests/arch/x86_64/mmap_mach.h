static void check_address_limits(void) {
  check(mmap((void *)(0x800000000000UL - PAGE_SIZE), 2 * PAGE_SIZE, PROT_READ | PROT_WRITE,
             MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED,
        "no mapping runs past the user's half");
  check(mmap((void *)0xffff800000000000UL, PAGE_SIZE, PROT_READ | PROT_WRITE,
             MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED,
        "no mapping lands in the kernel's half");
  check(mmap((void *)0xffffffff80000000UL, PAGE_SIZE, PROT_READ,
             MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED,
        "nor on the kernel's text");
  check(munmap((void *)0xffff800000000000UL, PAGE_SIZE) != 0,
        "nor is the kernel's half unmapped");
}
