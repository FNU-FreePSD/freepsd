#ifndef FREEPSD_PLATFORM_CONSOLE_H
#define FREEPSD_PLATFORM_CONSOLE_H

#include "font.h"

void platform_text_show(const vtcell_t *cells, int n);
void platform_text_cursor(int pos);
void platform_input_init(void);
int platform_idle_key(void);
int platform_cpu_id(void);
void platform_stop_cpus(void);
void platform_backtrace(void *frame);

#endif
