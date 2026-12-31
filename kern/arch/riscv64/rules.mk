RV_BOOT=yes
# QEMU virt boot and test rules for the RISC-V port.
KERN_CFLAGS+=-Wframe-larger-than=3072
RV_RAM?=256M
RV_DISPLAY?=-nographic
RV_NET?=-netdev user,id=rvnet -device virtio-net-device,netdev=rvnet
RV_GPU?=-device virtio-gpu-device
RV_INPUT?=-device virtio-keyboard-device -device virtio-mouse-device
RV_SWAP_MB?=64
QEMU_BASE=${QEMU} -machine virt -bios default -m ${RV_RAM} -smp ${CPUS} ${RV_DISPLAY} -no-reboot -global virtio-mmio.force-legacy=false ${RV_NET} ${RV_GPU} ${RV_INPUT}
QEMU_RUN=${QEMU_BASE} -kernel ${KERNEL} ${QEMU_EXTRA_OPTS}
DISK_KERNEL=${KERNEL}.disk
RV_DISK?=freepsd-${KERN_ARCH}.img
QEMU_DISK=${QEMU_BASE} -kernel ${DISK_KERNEL} \
    -device virtio-blk-device,drive=rootfs ${QEMU_EXTRA_OPTS}

.PHONY: qemu-gui qemu qemu-live qemu-disk disk-kernel smoke smoke-fdt smoke-ram smoke-disk

qemu-gui: ${KERNEL}
	${QEMU_RUN:S/-nographic/-display gtk -serial mon:stdio/}

qemu qemu-live: ${KERNEL}
	${QEMU_RUN}

${OBJDIR}/disk-root.o: ${BOOT_ARCHDIR}/root.S ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${KERN_CFLAGS} -c -o ${.TARGET} ${BOOT_ARCHDIR}/root.S

disk-kernel: ${DISK_KERNEL}
${DISK_KERNEL}: ${KERN_OBJS:N${OBJDIR}/boot/root.o} ${LWIP_OBJS} ${E1000_OBJS} ${LZ4_OBJS} ${ARCH_AUX_OBJS} ${OBJDIR}/disk-root.o ${KERN_LDSCRIPT} ${LIBRARY}
	${LD} ${KERN_LDFLAGS} -T ${KERN_LDSCRIPT} -o ${.TARGET} ${KERN_OBJS:N${OBJDIR}/boot/root.o} ${LWIP_OBJS} ${E1000_OBJS} ${LZ4_OBJS} ${ARCH_AUX_OBJS} ${OBJDIR}/disk-root.o ${LIBRARY}

qemu-disk: ${DISK_KERNEL} ${FS_IMG}
	RV_SWAP_MB=${RV_SWAP_MB:Q} sh tools/run-riscv64-disk.sh ${FS_IMG:Q} ${RV_DISK:Q} ${QEMU_DISK}

FDT_TEST=${OBJDIR}/tools/fdttest
${FDT_TEST}: ${TEST_ARCHDIR}/fdttest.c ${ARCHDIR}/fdt.c ${ARCHDIR}/board.h ${ARCHDIR}/machine/memlayout.h
	@mkdir -p ${.TARGET:H}
	${CC} -std=c11 -O2 -I. -I${ARCHDIR} -o ${.TARGET} ${.ALLSRC:M*.c}
smoke-fdt: ${FDT_TEST}
	${QEMU} -machine virt,dumpdtb=${FDT_TEST}.dtb -smp 4 -m 256M -nographic
	${FDT_TEST} <${FDT_TEST}.dtb

smoke: smoke-fdt smoke-ram smoke-disk
smoke-ram: ${KERNEL}
	RV_TEST_CPUS=${CPUS} sh tools/smoke-riscv64.sh ${QEMU_RUN}
smoke-disk: ${DISK_KERNEL} ${FS_IMG}
	RV_TEST_CPUS=${CPUS} sh tools/smoke-riscv64.sh --disk ${FS_IMG:Q} ${QEMU_DISK}
