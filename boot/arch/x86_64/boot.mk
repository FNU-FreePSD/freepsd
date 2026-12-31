# Track BIOS and UEFI separately, including builds within the same second.
VIDEO_MODE=${VBE_WIDTH:Uauto}x${VBE_HEIGHT:Uauto}-${VBE_FALLBACK_WIDTH}x${VBE_FALLBACK_HEIGHT}
.for dir in ${BOOT_ARCHDIR} ${BOOT_ARCHDIR}/uefi
.if !exists(${OBJDIR}/${dir}/video-mode-${VIDEO_MODE})
.PHONY: ${OBJDIR}/${dir}/video.o
.endif
.endfor

BOOT_CFLAGS=${CFLAGS} ${NOFPU_CFLAGS} -m32 -ffreestanding -nostdinc -I. -I${BOOT_ARCHDIR} -DVBE_FALLBACK_WIDTH=${VBE_FALLBACK_WIDTH} -DVBE_FALLBACK_HEIGHT=${VBE_FALLBACK_HEIGHT} ${VBE_FORCE}
BOOT_LDFLAGS=-m elf_i386
# PE32+
UEFI_CFLAGS=-target ${UEFI_TRIPLE} -ffreestanding -fno-builtin -mno-stack-arg-probe
UEFI_CFLAGS+=-fno-strict-aliasing -fno-stack-protector -fno-omit-frame-pointer
UEFI_CFLAGS+=-mno-red-zone -mno-mmx -mno-sse -O1 -std=c11 -Wall -Wextra
UEFI_CFLAGS+=-Wno-unknown-warning-option -Werror
UEFI_CFLAGS+=-MD -MP -nostdinc -I. -I${ABI_INCDIR} -DVBE_FALLBACK_WIDTH=${VBE_FALLBACK_WIDTH} -DVBE_FALLBACK_HEIGHT=${VBE_FALLBACK_HEIGHT} ${VBE_FORCE}
UEFI_LDFLAGS=-subsystem:efi_application -entry:efi_main -nodefaultlib
MBR_ELF=${OBJDIR}/boot/mbr.elf
MBR_BIN=${OBJDIR}/boot/mbr.bin
STAGE2_ELF=${OBJDIR}/boot/stage2.elf
STAGE2_BIN=${OBJDIR}/boot/stage2.bin
UEFI_RUNNER?=tools/run-uefi.sh
EFI_LOADER=${OBJDIR}/boot/uefi/BOOTX64.EFI
MBR_ASM=${BOOT_ARCHDIR}/stage_1.S
STAGE2_ASM=${BOOT_ARCHDIR}/entry.S ${BOOT_ARCHDIR}/a20.S ${BOOT_ARCHDIR}/realprot.S ${BOOT_ARCHDIR}/bios.S
STAGE2_SRCS=${BOOT_ARCHDIR}/main.c ${BOOT_ARCHDIR}/disk.c ${BOOT_ARCHDIR}/fat.c ${BOOT_ARCHDIR}/video.c ${BOOT_ARCHDIR}/coreboot.c ${BOOT_ARCHDIR}/usbhand.c ${BOOTCOMMON_SRCS}
UEFI_SRCS=${BOOT_ARCHDIR}/uefi/main.c ${BOOT_ARCHDIR}/uefi/file.c ${BOOT_ARCHDIR}/uefi/video.c ${BOOT_ARCHDIR}/uefi/mem.c ${BOOT_ARCHDIR}/uefi/pci.c
UEFI_ASM_SRCS=${BOOT_ARCHDIR}/uefi/tramp.S
MBR_OBJS=
STAGE2_OBJS=
UEFI_OBJS=
.for src in ${MBR_ASM}
MBR_OBJS+=${OBJDIR}/${src:R}.o
.endfor
.for src in ${STAGE2_ASM} ${STAGE2_SRCS}
STAGE2_OBJS+=${OBJDIR}/${src:R}.o
.endfor
.for src in ${UEFI_SRCS} ${UEFI_ASM_SRCS}
UEFI_OBJS+=${OBJDIR}/${src:R}.o
.endfor
.for src in ${BOOTCOMMON_SRCS}
UEFI_OBJS+=${OBJDIR}/efi/${src:R}.o
.endfor

${MBR_ELF}: ${MBR_OBJS}
	@mkdir -p ${.TARGET:H}
	${LD} ${BOOT_LDFLAGS} --image-base=0 -N -Ttext 0x600 -e start -o ${.TARGET} ${MBR_OBJS}

${MBR_BIN}: ${MBR_ELF}
	${OBJCOPY} -O binary -j .stage_1 ${.ALLSRC} ${.TARGET}

${STAGE2_ELF}: ${STAGE2_OBJS} ${BOOT_ARCHDIR}/stage2.ld
	@mkdir -p ${.TARGET:H}
	${LD} ${BOOT_LDFLAGS} --image-base=0 -N -T ${BOOT_ARCHDIR}/stage2.ld -o ${.TARGET} ${STAGE2_OBJS}

${STAGE2_BIN}: ${STAGE2_ELF}
	${OBJCOPY} -O binary ${.ALLSRC} ${.TARGET}

${EFI_LOADER}: ${UEFI_OBJS}
	@mkdir -p ${.TARGET:H}
	${LDPE} ${UEFI_LDFLAGS} -out:${.TARGET} ${UEFI_OBJS}

.for src in ${UEFI_SRCS} ${UEFI_ASM_SRCS}
${OBJDIR}/${src:R}.o: ${src} ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${UEFI_CFLAGS} ${src:M*.S:C/.+/${ASM_CFLAGS}/} -c -o ${.TARGET} ${src}
.if ${src:T} == "video.c"
	@rm -f ${.TARGET:H}/video-mode-*
	@touch ${.TARGET:H}/video-mode-${VIDEO_MODE}
.endif
.endfor
.for src in ${BOOTCOMMON_SRCS}
${OBJDIR}/efi/${src:R}.o: ${src} ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${UEFI_CFLAGS} -c -o ${.TARGET} ${src}
.if ${src:T} == "video.c"
	@rm -f ${.TARGET:H}/video-mode-*
	@touch ${.TARGET:H}/video-mode-${VIDEO_MODE}
.endif
.endfor

.for src in ${MBR_ASM} ${STAGE2_ASM} ${STAGE2_SRCS}
${OBJDIR}/${src:R}.o: ${src} ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${BOOT_CFLAGS} ${src:M*.S:C/.+/${ASM_CFLAGS}/} -c -o ${.TARGET} ${src}
.if ${src:T} == "video.c"
	@rm -f ${.TARGET:H}/video-mode-*
	@touch ${.TARGET:H}/video-mode-${VIDEO_MODE}
.endif
.endfor

BOOT_DEPS=${MBR_ASM} ${STAGE2_ASM} ${STAGE2_SRCS} ${UEFI_SRCS} ${UEFI_ASM_SRCS}
BOOT_INPUTS=${MBR_BIN} ${MBR_ELF} ${STAGE2_BIN} ${EFI_LOADER}
IMAGE_ARGS=${MBR_BIN} ${MBR_ELF} ${STAGE2_BIN} ${KERNEL_BOOT} ${FS_IMG} ${EFI_LOADER}
IMAGE_BUILDER=tools/mkimage.sh
