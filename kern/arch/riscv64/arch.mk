TARGET_TRIPLE=riscv64-unknown-none-elf
RV_FLAGS=-march=rv64imafdc_zicsr_zifencei -mabi=lp64 -mcmodel=medany -mno-relax -msmall-data-limit=0 -ffreestanding -fsigned-char
KERN_ARCH_CFLAGS=${RV_FLAGS} -DFNU_NO_HIBERNATE -DFNU_NO_PTRACE
KERN_LDFLAGS=-m elf64lriscv --gc-sections
KERN_LDSCRIPT=${ARCHDIR}/kernel.ld
KERN_ASM_SRCS=${ARCHDIR}/trap.S ${ARCHDIR}/fpu_asm.S
QEMU?=qemu-system-riscv64
ARCHOBJDIR=${OBJDIR}/${ARCHDIR}
BOOT_OBJS=${OBJDIR}/boot/rv_entry.o ${OBJDIR}/boot/root.o
KERN_EXTRA_OBJS=${BOOT_OBJS}
LIB_ARCH_CFLAGS=${RV_FLAGS}
