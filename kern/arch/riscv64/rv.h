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
