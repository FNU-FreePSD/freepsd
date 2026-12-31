#ifndef FREEPSD_PLATFORM_H
#define FREEPSD_PLATFORM_H

struct fnu_bootinfo;

void platform_bootstrap(struct fnu_bootinfo *bi);
void platform_cpu_init(void);
void platform_intr_init(void);
void platform_report(void);
void platform_start_cpus(void);
void platform_devices(void);
void platform_attach(void);
void platform_threads(void);
int platform_pm_trace(void);
void platform_suspend_timer(void);
void platform_console_intr(void);
void platform_storage_init(void);
void platform_run(void) __attribute__((noreturn));

#endif
