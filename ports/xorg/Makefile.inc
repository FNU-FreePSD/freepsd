# Build the X.Org files once for the shared system tree.
X11_INCDIR?=/usr/include/X11
XORG_CFLAGS=-target ${TARGET_TRIPLE} ${USER_ARCH_CFLAGS} -nostdinc -I${ABI_INCDIR} -I${USER_INCDIR} -I${USER_INCROOT} -I${USER_ARCHDIR} -I.
XORG_DIR=${OBJDIR}/xorg
XORG_INPUTS!=find ports/xorg -type f ! -name "*.pyc" -print
XORG_STAMP=${XORG_DIR}/install/usr/bin/Xorg
${XORG_STAMP}: ${XORG_INPUTS} ${CPP_HEADERS} ${MAKEFILE_DEP} ${LIB_util} ${LIB_z} ${LIB_m} ${LIB_c} ${LIB_fnu} ${USER_CRT} \
    kern/teken.c kern/teken*.h ${OBJDIR}/kern/teken_state.h
	CC=${CC:Q} AR=${AR:Q} LD=${LD:Q} XORG_CFLAGS=${XORG_CFLAGS:Q} USER_LDFLAGS=${USER_LDFLAGS:Q} \
	    python3 -B ports/xorg/build.py ${OBJDIR:Q} ${USER_CRT:Q} ${X11_INCDIR:Q}
