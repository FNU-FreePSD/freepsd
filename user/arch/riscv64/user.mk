USER_ARCH_CFLAGS=-march=rv64gc -mabi=lp64d -fsigned-char
OBJCOPY_STRIP=--strip-all
USER_LDSCRIPT=${USER_ARCHDIR}/user.ld
LIB_ARCH=riscv64
LIBM_LDBL=ld128
LIBM_LONG=
LIB_m_EXTRA=lib/libm/arch/riscv64/long_double.c
LIB_c_CFLAGS+=-Ithird_party/compiler-rt/builtins
LIB_c_EXTRA=third_party/compiler-rt/builtins/fp_mode.c \
	third_party/compiler-rt/builtins/addtf3.c \
	third_party/compiler-rt/builtins/subtf3.c \
	third_party/compiler-rt/builtins/multf3.c \
	third_party/compiler-rt/builtins/divtf3.c \
	third_party/compiler-rt/builtins/comparetf2.c \
	third_party/compiler-rt/builtins/extenddftf2.c \
	third_party/compiler-rt/builtins/extendsftf2.c \
	third_party/compiler-rt/builtins/trunctfdf2.c \
	third_party/compiler-rt/builtins/trunctfsf2.c \
	third_party/compiler-rt/builtins/floatsitf.c \
	third_party/compiler-rt/builtins/floatunsitf.c \
	third_party/compiler-rt/builtins/floatditf.c \
	third_party/compiler-rt/builtins/floatunditf.c \
	third_party/compiler-rt/builtins/fixtfsi.c \
	third_party/compiler-rt/builtins/fixunstfsi.c \
	third_party/compiler-rt/builtins/fixtfdi.c \
	third_party/compiler-rt/builtins/fixunstfdi.c \
	third_party/compiler-rt/builtins/powitf2.c
RV_PAYLOAD=boot/install.img
PROG_fnuinstall_CFLAGS=-DFNU_INSTALL_FILE='"/${RV_PAYLOAD}"'
