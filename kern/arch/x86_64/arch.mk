TARGET_TRIPLE=x86_64-unknown-none-elf
NOFPU_CFLAGS=-mno-mmx -mno-sse -mno-sse2 -mno-sse3 -mno-ssse3 -mno-sse4.1 -mno-sse4.2 -mfpmath=387
KERN_ARCH_CFLAGS=${NOFPU_CFLAGS} -mno-red-zone -m64 -mcmodel=kernel
KERN_LDFLAGS=-m elf_x86_64
KERN_LDSCRIPT=${ARCHDIR}/kernel.ld
KERN_ASM_SRCS=${ARCHDIR}/entry.S ${ARCHDIR}/swtch.S ${ARCHDIR}/trapasm.S \
	${ARCHDIR}/sigtramp.S ${ARCHDIR}/msrtry.S ${ARCHDIR}/copy.S ${ARCHDIR}/wakeup.S ${ARCHDIR}/setjmp.S
QEMU?=qemu-system-x86_64
ARCHOBJDIR=${OBJDIR}/${ARCHDIR}
ENTRYOTHER=${ARCHOBJDIR}/entryother
REALMODE=${ARCHOBJDIR}/rmtramp
WAKECODE=${ARCHOBJDIR}/wakecode
BLOBS=${ARCHOBJDIR}/blobs.o
UEFI_TRIPLE=x86_64-unknown-windows
ARCH_BLOBS=${ENTRYOTHER} ${REALMODE} ${WAKECODE}
VECTOR_SRC=${ARCHOBJDIR}/generated/vectors.S
KERN_EXTRA_OBJS=${VECTOR_SRC:R}.o

LIB_ARCH_CFLAGS=${NOFPU_CFLAGS} -m64
ACPI_DIR=${ARCHDIR}/acpi
KERN_ARCH_CFLAGS+=-I${ACPI_DIR}
ARCH_AUX_DIR=third_party/x86emu
ARCH_AUX_DRIVER=${ARCHDIR}/drivers/x86bios.c
ARCH_AUX_SRCS=${ARCH_AUX_DIR}/x86emu.c
ARCH_AUX_CFLAGS=-I${ARCH_AUX_DIR}/port -I${ARCH_AUX_DIR}
