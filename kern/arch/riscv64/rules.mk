RV_BOOT=yes
# QEMU virt boot and test rules for the RISC-V port.
KERN_CFLAGS+=-Wframe-larger-than=3072
RV_RAM?=256M
RV_DISPLAY?=-nographic
RV_NET?=-netdev user,id=rvnet -device virtio-net-device,netdev=rvnet
RV_GPU?=-device virtio-gpu-device
RV_INPUT?=-device virtio-keyboard-device -device virtio-mouse-device
RV_SWAP_MB?=64
RV_MACHINE?=virt
RV_BIOS?=default
QEMU_BASE=${QEMU} -machine ${RV_MACHINE} -bios ${RV_BIOS:Q} -m ${RV_RAM} -smp ${CPUS} ${RV_DISPLAY} -no-reboot -global virtio-mmio.force-legacy=false ${RV_NET} ${RV_GPU} ${RV_INPUT}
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

.PHONY: smoke-pci installer qemu-install
smoke-pci: ${KERNEL}
	RV_TEST_NIC=em0 RV_TEST_CPUS=${CPUS} sh tools/smoke-riscv64.sh ${QEMU_RUN:S/virtio-net-device/e1000/}

RV_FLASH=${OBJDIR}/boot/flash.bin
RV_BOOT_PART=${OBJDIR}/boot/bootpart.img
RV_FLASH_SRCS=${BOOT_ARCHDIR}/flash.S ${BOOT_ARCHDIR}/flash.c ${ARCHDIR}/fdt.c
${RV_FLASH}: ${RV_FLASH_SRCS} ${BOOT_ARCHDIR}/flash.ld ${LIBRARY} ${ARCHDIR}/board.h ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} -target ${TARGET_TRIPLE} ${RV_FLAGS} -fno-builtin -fno-pic -Os -ffunction-sections -nostdlib -I. -I${ARCHDIR} -Iinc/arch/${KERN_ARCH} -Wl,--gc-sections,-T,${BOOT_ARCHDIR}/flash.ld ${RV_FLASH_SRCS} ${LIBRARY} -o ${.TARGET}.elf
	${OBJCOPY} -O binary ${.TARGET}.elf ${.TARGET}
	truncate -s 32M ${.TARGET}
${RV_BOOT_PART}: ${DISK_KERNEL} tools/rv-boot-image.py
	@mkdir -p ${.TARGET:H}
	${OBJCOPY} -O binary ${DISK_KERNEL} ${.TARGET}.flat
	python3 tools/rv-boot-image.py ${.TARGET}.flat ${.TARGET}
.PHONY: qemu-installed rv-flash
rv-flash: ${RV_FLASH} ${RV_BOOT_PART}
qemu-installed: ${RV_FLASH}
	sh tools/run-riscv64-disk.sh ${FS_IMG:Q} ${RV_DISK:Q} --installed ${QEMU_BASE} \
	    -drive if=pflash,unit=0,format=raw,readonly=on,file=${RV_FLASH:Q} -device virtio-blk-device,drive=rootfs ${QEMU_EXTRA_OPTS}

RV_INSTALL_RAM?=768M
RV_INSTALL_IMAGE=${OBJDIR}/INSTALL.img
RV_INSTALL_FS=${OBJDIR}/installer-${RV_SWAP_MB}.ufs
installer: ${RV_INSTALL_IMAGE} ${RV_FLASH}
${RV_INSTALL_FS}: ${RV_BOOT_PART} ${FS_IMG} tools/run-riscv64-disk.sh
	@set -eu; tree=$$(mktemp -d); trap 'rm -rf "$$tree" "${.TARGET}.tmp"' EXIT; \
	cp -Rp ${ROOT_TREE}/. "$$tree"; mkdir -p "$$tree/${RV_PAYLOAD:H}"; \
	test ${RV_SWAP_MB:Q} -gt 0; \
	RV_BOOT_IMAGE=${RV_BOOT_PART:Q} RV_SWAP_MB=${RV_SWAP_MB:Q} sh tools/run-riscv64-disk.sh ${FS_IMG:Q} "$$tree/${RV_PAYLOAD}"; \
	sh tools/mkufs.sh ${MKIMG} ${.TARGET}.tmp $$((3 * ${RAMDISK_MB} + 2 * ${RV_SWAP_MB})) FNU-INSTALL "$$tree"; \
	mv ${.TARGET}.tmp ${.TARGET}
${OBJDIR}/install-root.o: ${BOOT_ARCHDIR}/root.S ${RV_INSTALL_FS}
	${CC} ${KERN_CFLAGS} -DRV_INSTALLER -DROOT_IMAGE='"${RV_INSTALL_FS}"' -c -o ${.TARGET} ${BOOT_ARCHDIR}/root.S
RV_INSTALL_OBJS=${KERN_OBJS:N${OBJDIR}/boot/root.o} ${LWIP_OBJS} ${E1000_OBJS} ${LZ4_OBJS} ${ARCH_AUX_OBJS} ${OBJDIR}/install-root.o
${RV_INSTALL_IMAGE}: ${RV_INSTALL_OBJS} ${KERN_LDSCRIPT} ${LIBRARY}
	${LD} ${KERN_LDFLAGS} -T ${KERN_LDSCRIPT} -o ${.TARGET} ${RV_INSTALL_OBJS} ${LIBRARY}
qemu-install: installer
	sh tools/run-riscv64-disk.sh ${FS_IMG:Q} ${RV_DISK:Q} --new $$((${RAMDISK_MB} + ${RV_SWAP_MB} + 16)) \
	    ${QEMU_BASE:S/${RV_RAM}/${RV_INSTALL_RAM}/} -kernel ${RV_INSTALL_IMAGE:Q} -device virtio-blk-device,drive=rootfs ${QEMU_EXTRA_OPTS}

.PHONY: smoke-install smoke-hibernate
RV_SYSTEM_TEST=python3 tools/test-riscv64.py ${FS_IMG:Q} ${DISK_KERNEL:Q} --qemu ${QEMU:Q}
smoke-install: installer
	${RV_SYSTEM_TEST} --flash ${RV_FLASH:Q} --installer ${RV_INSTALL_IMAGE:Q} --size $$((${RAMDISK_MB} + ${RV_SWAP_MB} + 16))
smoke-hibernate: ${DISK_KERNEL} ${FS_IMG}
	${RV_SYSTEM_TEST} --cpus ${CPUS}
