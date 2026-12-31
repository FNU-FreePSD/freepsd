#ifndef FREEPSD_BOOT_VM_H
#define FREEPSD_BOOT_VM_H

#include "inc/types.h"

typedef void (*boot_table_fn)(uint64_t pa, uint64_t lo, uint64_t hi);
void hat_boot_tables(uint64_t lo, uint64_t hi, boot_table_fn visit);
uint64_t hat_resume_pages(uint64_t pages);
uint64_t hat_resume_setup(uint64_t base, uint64_t pages);
uchar *hat_resume_addr(uint64_t pa);

#endif
