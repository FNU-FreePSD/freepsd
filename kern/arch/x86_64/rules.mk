${ENTRYOTHER}: ${ARCHDIR}/entryother.S ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${CFLAGS} ${ASM_CFLAGS} -m32 -nostdinc -I. -I${ARCHDIR} -Ikern -MT ${.TARGET} -c -o ${.TARGET}.o ${ARCHDIR}/entryother.S
	${LD} -m elf_i386 --image-base=0 -N -e start -Ttext 0 -o ${.TARGET}.out ${.TARGET}.o
	${OBJCOPY} -S -O binary ${.TARGET}.out ${.TARGET}
	${OBJDUMP} -S ${.TARGET}.o > ${.TARGET}.asm

${REALMODE}: ${ARCHDIR}/rmtramp.S kern/realmode.h ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${CFLAGS} ${ASM_CFLAGS} -m32 -nostdinc -I. -I${ARCHDIR} -Ikern -MT ${.TARGET} -c -o ${.TARGET}.o ${ARCHDIR}/rmtramp.S
	${LD} -m elf_i386 --image-base=0 -N -e realmode_enter -Ttext 0 -o ${.TARGET}.out ${.TARGET}.o
	${OBJCOPY} -S -O binary ${.TARGET}.out ${.TARGET}
	${OBJDUMP} -S ${.TARGET}.o > ${.TARGET}.asm

# from OBJDIR: ld -b binary bakes the path in
${WAKECODE}: ${ARCHDIR}/wakecode.S ${ACPI_DIR}/wake.h ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${CFLAGS} ${ASM_CFLAGS} -m32 -nostdinc -I. -I${ARCHDIR} -Ikern -I${ACPI_DIR} -MT ${.TARGET} -c -o ${.TARGET}.o ${ARCHDIR}/wakecode.S
	${LD} -m elf_i386 --image-base=0 -N -e wakeup_start -Ttext 0 -o ${.TARGET}.out ${.TARGET}.o
	${OBJCOPY} -S -O binary ${.TARGET}.out ${.TARGET}
	${OBJDUMP} -S ${.TARGET}.o > ${.TARGET}.asm

${BLOBS}: ${ARCH_BLOBS} ${MAKEFILE_DEP}
	cd ${.TARGET:H} && ${LD} -r ${KERN_LDFLAGS} -b binary -o ${.TARGET:T} \
		${ARCH_BLOBS:T}

${VECTOR_SRC}: ${ARCHDIR}/vectors.sh
	@mkdir -p ${.TARGET:H}
	tr -d '\r' < ${.ALLSRC} | sh > ${.TARGET}

${VECTOR_SRC:R}.o: ${VECTOR_SRC} ${MAKEFILE_DEP}
	${CC} ${KERN_CFLAGS} ${ASM_CFLAGS} -c -o ${.TARGET} ${VECTOR_SRC}

.sinclude "${VECTOR_SRC:R}.d"
.for blob in ${ARCH_BLOBS}
.sinclude "${blob}.d"
.endfor
