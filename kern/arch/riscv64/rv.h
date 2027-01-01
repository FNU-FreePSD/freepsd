#pragma once
void rv_trap(void);
void timer_arm(void);
int virtio_blk_init(void);
void plic_enable(unsigned irq, void (*handler)(void));
void plic_dispatch(void);
void rv_start_harts(void);
void rv_release_harts(void);
void rv_net_init(void);
void rv_gpu_init(void);
void rv_input_init(void);
void rv_io_stop(void);
void rv_net_resume(void);
void rv_input_resume(void);
void rv_gpu_resume(void);
void rv_disk_resume(void);
void rv_hibernate_init(void);
void rv_poweroff(void) __attribute__((noreturn));
void rv_wait_parked(void);

struct proc;
void rv_db_restore(struct proc *);
void rv_db_remove(void);
int rv_db_hit(struct proc *, uintptr_t);
uint32_t rv_pci_identity(uint32_t);
