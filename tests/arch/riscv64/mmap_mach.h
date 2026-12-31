static void check_address_limits(void) {
  check(mmap((void *)(0x40000000UL - PAGE_SIZE), 2 * PAGE_SIZE, PROT_READ | PROT_WRITE,
             MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED,
        "no mapping runs past the user top");
  check(mmap((void *)0x80000000UL, PAGE_SIZE, PROT_READ | PROT_WRITE,
             MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED,
        "no mapping lands above the user top");
  check(mmap((void *)0x0, PAGE_SIZE, PROT_READ,
             MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED,
        "the null page is not mapped");
  check(munmap((void *)0x80000000UL, PAGE_SIZE) != 0,
        "no unmapping above the user top");
}
