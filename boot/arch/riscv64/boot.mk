# QEMU virt boots the kernel ELF directly through OpenSBI.
BOOT_DEPS=${BOOT_ARCHDIR}/entry.S ${BOOT_ARCHDIR}/root.S
BOOT_INPUTS=
IMAGE_ARGS=${KERNEL_BOOT}
IMAGE_BUILDER=tools/mkimage-riscv.sh

${OBJDIR}/boot/rv_entry.o: ${BOOT_ARCHDIR}/entry.S ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${KERN_CFLAGS} -c -o ${.TARGET} ${BOOT_ARCHDIR}/entry.S

${OBJDIR}/boot/root.o: ${BOOT_ARCHDIR}/root.S ${FS_IMG} ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${KERN_CFLAGS} -DROOT_IMAGE='"${FS_IMG}"' -c -o ${.TARGET} ${BOOT_ARCHDIR}/root.S
