# Build the X.Org files once for the shared system tree.
XORG_DIR=${OBJDIR}/xorg
XORG_INPUTS!=find ports/xorg -type f ! -name "*.pyc" -print
XORG_STAMP=${XORG_DIR}/install/usr/bin/Xorg
${XORG_STAMP}: ${XORG_INPUTS} ${LIB_util} ${LIB_z} ${LIB_m} ${LIB_c} ${LIB_fnu} ${USER_CRT} \
    kern/teken.c kern/teken*.h ${OBJDIR}/kern/teken_state.h
	python3 -B ports/xorg/build.py ${OBJDIR}
