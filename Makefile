# PRONINX, for bmake

KERN_ARCH?=x86_64
.if ${KERN_ARCH} != "x86_64"
OBJDIR?=obj/${KERN_ARCH}
.else
OBJDIR?=obj
.endif
.OBJDIR: ${.CURDIR}

# sys.mk sets these: never ?= or +=
CC=clang
LD=ld.lld
AR=llvm-ar
OBJCOPY=llvm-objcopy
LDPE=lld-link
OBJDUMP=llvm-objdump
OBJCOPY_STRIP?=--strip-debug
LLDB?=lldb
QEMU_VIDEO_OPTS?=-device virtio-vga -display gtk,zoom-to-fit=off
# bmake VBE_WIDTH=1600 VBE_HEIGHT=900
VBE_FALLBACK_WIDTH?=1024
VBE_FALLBACK_HEIGHT?=768
VBE_FORCE=
.if (defined(VBE_WIDTH) && !defined(VBE_HEIGHT)) || (!defined(VBE_WIDTH) && defined(VBE_HEIGHT))
.error Set VBE_WIDTH and VBE_HEIGHT together
.endif
.if defined(VBE_WIDTH) && defined(VBE_HEIGHT)
VBE_FORCE=-DVBE_WIDTH=${VBE_WIDTH} -DVBE_HEIGHT=${VBE_HEIGHT}
.endif
.for dim in VBE_WIDTH VBE_HEIGHT VBE_FALLBACK_WIDTH VBE_FALLBACK_HEIGHT
.if defined(${dim})
.if empty(${dim}) || !empty(${dim}:C/[0-9]//g) || !empty(${dim}:M0*) || ${${dim}} > 65535
.error ${dim} must be a decimal integer from 1 to 65535 without leading zeros
.endif
.endif
.endfor
CPUS?=2
QEMU_SMP_OPTS?=-smp cpus=${CPUS},sockets=${CPUS}
QEMU_NET_OPTS?=-netdev user,id=proninx-net0 -device e1000,netdev=proninx-net0


ARCHROOT=kern/arch
BOOT_ARCHDIR=boot/arch/${KERN_ARCH}
USER_ARCHDIR=user/arch/${KERN_ARCH}
TEST_ARCHDIR=tests/arch/${KERN_ARCH}
USER_INCROOT=include
ABI_INCROOT=inc
USER_INCDIR=${USER_INCROOT}/arch/${KERN_ARCH}
ABI_INCDIR=${ABI_INCROOT}/arch/${KERN_ARCH}
ARCHDIR=${ARCHROOT}/${KERN_ARCH}
.if !exists(${ARCHDIR}/arch.mk)
.error Unsupported KERN_ARCH=${KERN_ARCH}
.endif
.include "${ARCHDIR}/arch.mk"

# no host macros
CFLAGS=-target ${TARGET_TRIPLE} -I${ABI_INCDIR}
CFLAGS+=-fno-pic -static -fno-builtin -fno-strict-aliasing -MD -MP -g
CFLAGS+=-fno-asynchronous-unwind-tables -fno-unwind-tables
CFLAGS+=-fno-omit-frame-pointer -O1 -std=c11 -Wall -Wextra
CFLAGS+=-Wno-unknown-warning-option -Werror
CFLAGS+=-fno-stack-protector -fno-pie
KERN_CFLAGS=${CFLAGS} ${KERN_ARCH_CFLAGS} -I${ARCHDIR} -nostdinc -I. -D_KERNEL -Wframe-larger-than=2047
.if defined(PLATFORM_BUILD)
.include "${PLATFORM_BUILD}"
.else
LIB_CFLAGS=${CFLAGS} ${LIB_ARCH_CFLAGS} -nostdinc -I.
USER_CFLAGS=${CFLAGS} ${USER_ARCH_CFLAGS} -nostdinc -I${USER_INCDIR} -I${USER_INCROOT} -I${USER_ARCHDIR} -I.
LIBC_CFLAGS=-Ilib/libc/include -Ilib/libc/gdtoa -Ilib/libc/arch \
	-include lib/libc/include/namespace.h -DFLOATING_POINT
DTOA_CFLAGS=-Ilib/libc/gdtoa -DINFNAN_CHECK -DNO_FENV_H -DUSE_LOCALE
ASM_CFLAGS=-DLOCORE
.include "${USER_ARCHDIR}/user.mk"
USER_LDFLAGS=-T ${USER_LDSCRIPT}

MAKEFILE_DEP=${.CURDIR}/Makefile ${ARCHDIR}/arch.mk ${ARCHDIR}/rules.mk ${BOOT_ARCHDIR}/boot.mk ${USER_ARCHDIR}/user.mk

KERNEL=${OBJDIR}/kern/kernel
KERNEL_BOOT=${OBJDIR}/kern/kernel.boot
LIBRARY=${OBJDIR}/lib/libPRONINX_${KERN_ARCH}.a
MKIMG=${OBJDIR}/tools/mkimg
FONTCVT=${OBJDIR}/tools/fontcvt
PRONINX_IMG=${OBJDIR}/PRONINX.img
FS_IMG=${OBJDIR}/fs.img

# both loaders
BOOTCOMMON_SRCS=boot/gpt.c boot/ufs2read.c boot/rootconf.c boot/autoboot.c
.include "${BOOT_ARCHDIR}/boot.mk"

KERN_COMMON_SRCS!=cd ${.CURDIR} && find kern -path ${ARCHROOT} -prune -o -type f -name '*.c' -print
KERN_ARCH_SRCS!=cd ${.CURDIR} && find ${ARCHDIR} -type f -name '*.c' -print
KERN_SRCS=${KERN_COMMON_SRCS} ${KERN_ARCH_SRCS}
.include "kern/net/lwip/sources.mk"
# zlib, Z_SOLO
ZLIB_SRCS=third_party/zlib/adler32.c third_party/zlib/deflate.c third_party/zlib/inffast.c third_party/zlib/inflate.c third_party/zlib/inftrees.c third_party/zlib/trees.c third_party/zlib/zutil.c
ZLIB_CFLAGS=-DZ_SOLO -DNO_GZIP -Ithird_party/zlib
# LZ4 for the hibernation image. the rest of it keeps 16 KB on the stack, whatever
LZ4_SRCS=third_party/lz4/lz4.c
LZ4_FRAMES=-Wno-frame-larger-than
CC_INCLUDE!=${CC} -print-resource-dir
LZ4_CFLAGS=-ffreestanding -isystem ${CC_INCLUDE}/include -DLZ4_FREESTANDING=1 -DLZ4_memcpy=__builtin_memcpy -DLZ4_memmove=__builtin_memmove -DLZ4_memset=__builtin_memset -Ithird_party/lz4
# Intel shared code
E1000_SRCS!=cd ${.CURDIR} && find third_party/e1000 -type f -name '*.c' -print
LIB_SRCS=lib/string.c lib/ffs.c
USER_CRT_SRC=${USER_ARCHDIR}/crt0.S
CSU_OBJDIR=${OBJDIR}/csu/${KERN_ARCH}
USER_CRT=${CSU_OBJDIR}/${USER_CRT_SRC:T:R}.o
# no POSIX module
FNU_CRT_SRC=${USER_ARCHDIR}/fnucrt.S
FNU_CRT=${CSU_OBJDIR}/${FNU_CRT_SRC:T:R}.o
FNU_ONLY=tests/fnuonly.c tests/fnuthreads.c
# LIBRARIES
LIBS=fnu c util z crypt ssh m cpp
LIB_cpp_SRCS=lib/libcpp/lex.c lib/libcpp/macro.c lib/libcpp/expr.c lib/libcpp/process.c
LIBS.cpp=cpp
LIBS.cpptest=cpp
LIB_fnu_SRCS=${USER_ARCHDIR}/usys.S lib/libfnu/table.c lib/libfnu/net.c lib/libfnu/errstr.c \
	lib/libfnu/resolve.c
# included by regexec.c
LIB_c_SRCS!=cd ${.CURDIR} && find lib/libc lib/libc/arch/${LIB_ARCH} -path lib/libc/arch -prune -o -type f \( -name '*.c' -o -name '*.S' \) ! -name engine.c -print
LIB_c_SRCS+=${LIB_SRCS} ${LIB_c_EXTRA}
LIB_c_INCS=${LIBC_CFLAGS}
# libutil
LIB_util_SRCS!=cd ${.CURDIR} && find lib/libutil -type f -name '*.c' -print
LIB_util_INCS=-Ilib/libc/gen
LIB_z_SRCS=${ZLIB_SRCS}
.for f in compress.c crc32.c gzclose.c gzlib.c gzread.c gzwrite.c infback.c uncompr.c
LIB_z_SRCS+=third_party/zlib/${f}
.endfor
LIB_z_INCS=-Ithird_party/zlib -DHAVE_UNISTD_H -DHAVE_STDARG_H
# libm
LIBM_COMMON=b_exp__D.c b_log__D.c b_tgamma.c \
	e_acos.c e_acosf.c e_acosh.c e_acoshf.c e_asin.c e_asinf.c \
	e_atan2.c e_atan2f.c e_atanh.c e_atanhf.c e_cosh.c e_coshf.c e_exp.c \
	e_expf.c e_fmod.c e_fmodf.c e_hypot.c e_hypotf.c e_j0.c e_j0f.c \
	e_j1.c e_j1f.c e_jn.c e_jnf.c e_lgamma_r.c e_lgammaf_r.c e_log.c \
	e_log10.c e_log10f.c e_log2.c e_log2f.c e_logf.c e_pow.c e_powf.c \
	e_rem_pio2.c \
	e_rem_pio2f.c e_remainder.c e_remainderf.c e_scalb.c e_scalbf.c \
	e_sinh.c e_sinhf.c e_sqrt.c e_sqrtf.c \
	fenv.c \
	k_cos.c k_cosf.c k_rem_pio2.c k_rem_pio2f.c k_sin.c k_sinf.c \
	k_tan.c k_tanf.c \
	s_lround.c s_lroundf.c s_llround.c s_llroundf.c \
	s_asinh.c s_asinhf.c s_atan.c s_atanf.c s_cabsf.c \
	s_cacosf.c s_cacoshf.c s_cargf.c \
	s_casinf.c s_casinhf.c s_catanf.c \
	s_catanhf.c s_cbrt.c s_cbrtf.c s_ccosf.c \
	s_ccoshf.c s_ceil.c \
	s_ceilf.c s_cexpf.c s_clogf.c \
	s_copysign.c s_copysignf.c s_cos.c s_cosf.c s_cpowf.c \
	s_csinf.c \
	s_csinhf.c s_csqrtf.c s_ctanf.c \
	s_ctanhf.c s_erf.c s_erff.c s_exp2.c s_exp2f.c s_expm1.c s_expm1f.c \
	s_fabsf.c s_fma.c s_fmaf.c \
	s_floor.c s_floorf.c s_frexpf.c s_ilogb.c s_ilogbf.c \
	s_log1p.c \
	s_log1pf.c s_logb.c s_logbf.c s_llrint.c s_llrintf.c s_lrint.c \
	s_lrintf.c s_modff.c s_nan.c s_nearbyint.c s_nextafter.c \
	s_nextafterf.c s_nexttowardf.c s_remquo.c s_remquof.c s_rint.c \
	s_rintf.c \
	s_scalbn.c s_scalbnf.c s_significand.c \
	s_significandf.c s_sin.c s_sinf.c s_sincos.c s_sincosf.c \
	s_tan.c s_tanf.c s_tanh.c s_tanhf.c s_trunc.c \
	s_truncf.c w_drem.c w_dremf.c w_gamma.c w_gamma_r.c w_gammaf.c \
	w_gammaf_r.c w_lgamma.c w_lgammaf.c
LIBM_LONG?=e_acoshl.c e_acosl.c e_asinl.c e_atan2l.c e_atanhl.c \
	e_coshl.c s_cabsl.c s_cacoshl.c s_cacosl.c s_cargl.c \
	s_casinhl.c s_casinl.c s_catanhl.c s_catanl.c s_ccoshl.c \
	s_ccosl.c s_cexpl.c s_cimagl.c s_clogl.c s_conjl.c s_cpowl.c \
	s_cprojl.c s_creall.c s_csinhl.c s_csinl.c s_csqrtl.c \
	s_ctanhl.c s_ctanl.c e_expl.c e_fmodl.c e_hypotl.c e_lgammal.c \
	e_log10l.c e_log2l.c e_logl.c e_powl.c e_remainderl.c \
	e_sinhl.c e_sqrtl.c e_tgammal.c invtrig.c k_cosl.c k_sinl.c \
	k_tanl.c polevll.c s_asinhl.c s_atanl.c s_cbrtl.c s_ceill.c \
	s_copysignl.c s_cosl.c s_erfl.c s_exp2l.c s_expm1l.c s_fabsl.c \
	s_floorl.c s_fmal.c s_fmaxl.c s_fminl.c s_frexpl.c s_ilogbl.c \
	s_llrintl.c s_llroundl.c s_log1pl.c s_logbl.c s_lrintl.c \
	s_lroundl.c s_modfl.c s_nanl.c s_nextafterl.c s_nexttoward.c \
	s_remquol.c s_rintl.c s_roundl.c s_scalbnl.c s_sinl.c s_sincosl.c \
	s_tanhl.c s_tanl.c s_truncl.c
LIBM_PURE=s_cabs.c s_cacos.c s_cacosh.c s_carg.c s_casin.c \
	s_casinh.c s_catan.c s_catanh.c s_ccos.c s_ccosh.c s_cexp.c \
	s_cimag.c s_cimagf.c s_clog.c s_conj.c s_conjf.c s_cpow.c \
	s_creal.c s_crealf.c s_csin.c s_csinh.c s_csqrt.c s_ctan.c \
	s_ctanh.c s_fdim.c s_fmax.c s_fmaxf.c s_fmin.c s_fminf.c \
	s_cproj.c s_cprojf.c s_round.c s_roundf.c s_scalbln.c s_signgam.c 
LIB_m_SRCS!=cd ${.CURDIR}/lib/libm && for f in ${LIBM_COMMON} ${LIBM_PURE} ${LIBM_LONG}; do \
	s=$${f%.c}.S; \
	if [ -e arch/${LIB_ARCH}/$$s ]; then echo lib/libm/arch/${LIB_ARCH}/$$s; \
	elif [ -e arch/${LIB_ARCH}/$$f ]; then echo lib/libm/arch/${LIB_ARCH}/$$f; \
	elif [ -e src/$$f ]; then echo lib/libm/src/$$f; \
	else echo lib/libm/src/${LIBM_LDBL}/$$f; fi; done | sort -u
LIB_m_SRCS+=${LIB_m_EXTRA}
LIB_m_INCS=-Ilib/libm/hidden -include lib/libm/hidden/namespace.h -Ilib/libm/src \
	-Ilib/libm/src/${LIBM_LDBL} -Ilib/libm/arch/${LIB_ARCH}
LIB_m_CFLAGS+=-std=gnu11
LIB_crypt_SRCS!=cd ${.CURDIR} && find lib/libcrypt lib/libcrypt/arch/${LIB_ARCH} -path lib/libcrypt/arch -prune -o -type f \( -name '*.c' -o -name '*.S' \) ! -name helper.c -print
LIB_crypt_INCS=-Ilib/libcrypt/hidden -Ilib/libcrypt -Ilib/libcrypt/arch/${LIB_ARCH} \
	-Ilib/libc/arch/${LIB_ARCH} -include lib/libc/include/namespace.h
# libssh
LIB_ssh_SRCS=user/ssh/chacha.c user/ssh/chacha_x4.c user/ssh/poly1305.c user/ssh/ed25519.c \
	user/ssh/smult_curve25519_ref.c user/ssh/keys.c user/ssh/transport.c
LIB_ssh_INCS=-Iuser/ssh
.for l in ${LIBS}
LIB_${l}=${OBJDIR}/lib/lib${l}.a
LIB_${l}_OBJS=
.for src in ${LIB_${l}_SRCS}
LIB_${l}_OBJS+=${OBJDIR}/lib${l}/${src:R}.o
.endfor
.endfor
HASH_HL=sha224 sha256 sha384 sha512 sha512_256
.for h in sha224 sha256 sha384 sha512
HASH_HL_SED_${h}=-e 's/hashinc/sha2.h/g' -e 's/HASH/${h:tu}/g' \
	-e 's/SHA[0-9][0-9][0-9]_CTX/SHA2_CTX/g'
.endfor
HASH_HL_SED_sha512_256=-e 's/hashinc/sha2.h/g' -e 's/HASH/SHA512_256/g' \
	-e 's/SHA512_256_CTX/SHA2_CTX/g'
.for h in ${HASH_HL}
LIB_crypt_OBJS+=${OBJDIR}/libcrypt/${h}hl.o
.endfor
LIBFNU=${LIB_fnu}
LIBC=${LIB_c}
USER_SRCS!=cd ${.CURDIR} && find user -maxdepth 1 -type f -name '*.c' -print
# tests
TEST_SRCS!=cd ${.CURDIR} && find tests -maxdepth 1 -type f -name '*.c' ! -name fnuonly.c ! -name fnuthreads.c ! -name sshtest.c -print
KERN_OBJS=
LWIP_OBJS=
E1000_OBJS=
LZ4_OBJS=
ARCH_AUX_OBJS=
LIB_OBJS=
USER_BINS=
.for src in ${KERN_SRCS} ${KERN_ASM_SRCS}
KERN_OBJS+=${OBJDIR}/${src:R}.o
.endfor
KERN_OBJS+=${KERN_EXTRA_OBJS}
.for src in ${LWIP_SRCS}
LWIP_OBJS+=${OBJDIR}/${src:R}.o
.endfor
.for src in ${LZ4_SRCS}
LZ4_OBJS+=${OBJDIR}/${src:R}.o
.endfor
.for src in ${ARCH_AUX_SRCS}
ARCH_AUX_OBJS+=${OBJDIR}/${src:R}.o
.endfor
.for src in ${E1000_SRCS}
E1000_OBJS+=${OBJDIR}/${src:R}.o
.endfor
.for src in ${LIB_SRCS}
LIB_OBJS+=${OBJDIR}/${src:R}.o
.endfor
.for src in ${USER_SRCS} ${TEST_SRCS}
USER_BINS+=${OBJDIR}/${src:R}
.endfor
# sh
SH_DIR=user/sh
SH_OBJ=${OBJDIR}/user/sh.d
SH_SRCS=alias.c arith_yacc.c arith_yylex.c cd.c bltin/echo.c error.c eval.c \
	histedit.c \
	exec.c expand.c input.c jobs.c kill.c mail.c main.c memalloc.c \
	miscbltin.c mystring.c options.c output.c parser.c printf.c redir.c \
	show.c test.c trap.c var.c
SH_GEN=builtins.c nodes.c syntax.c
SH_CFLAGS=-DSHELL -DNO_HISTORY -I${SH_OBJ} -I${SH_DIR}  
# host build tools
HOST_BSD=-D'__FBSDID(s)=' -D'__unused=__attribute__((__unused__))' -D'__dead2=__attribute__((__noreturn__))' -D'__printf0like(f,v)=__attribute__((__format__(__printf0__,f,v)))'
SH_OBJS=
.for src in ${SH_SRCS}
SH_OBJS+=${SH_OBJ}/${src:R}.o
.endfor
.for src in ${SH_GEN}
SH_OBJS+=${SH_OBJ}/${src:R}.o
.endfor
USER_BINS+=${OBJDIR}/user/sh
.for src in ${FNU_ONLY}
USER_BINS+=${OBJDIR}/${src:R}
.endfor
# MULTI-FILE PROGRAMS
PROGS=fnuinstall tr pax dd hexdump compress vi cp mv cmp xargs ls find grep sed diff awk install unifdef pr vis lam rs banner ed patch \
	ssh sshd sftp ssh-keygen sshtest
PROG_fnuinstall_DIR=user/fnuinstall
PROG_fnuinstall_SRCS=main.c dialog.c disk.c
PROG_fnuinstall_LIBS=crypt
PROG_tr_DIR=user/tr
PROG_tr_SRCS=tr.c str.c
PROG_pax_DIR=user/pax
PROG_pax_SRCS=ar_io.c ar_subs.c buf_subs.c cpio.c file_subs.c ftree.c \
	gen_subs.c getoldopt.c options.c pat_rep.c pax.c sel_subs.c tables.c \
	tar.c tty_subs.c
PROG_cp_DIR=user/cp
PROG_cp_SRCS=cp.c utils.c
PROG_mv_DIR=user/mv
PROG_mv_SRCS=mv.c cp.c rm.c
PROG_cmp_DIR=user/cmp
PROG_cmp_SRCS=cmp.c misc.c regular.c special.c
PROG_xargs_DIR=user/xargs
PROG_xargs_SRCS=xargs.c strnsubst.c
PROG_ls_DIR=user/ls
PROG_ls_SRCS=cmp.c ls.c main.c print.c util.c utf8.c
PROG_ls_LIBS=util
PROG_find_DIR=user/find
PROG_find_SRCS=find.c function.c ls.c main.c misc.c operator.c option.c
PROG_grep_DIR=user/grep
PROG_grep_SRCS=binary.c file.c grep.c mmfile.c queue.c util.c
PROG_grep_CFLAGS=-Ithird_party/zlib
PROG_grep_LIBS=z
PROG_sed_DIR=user/sed
PROG_sed_SRCS=compile.c main.c misc.c process.c
PROG_diff_DIR=user/diff
PROG_diff_SRCS=diff.c diffdir.c diffreg.c xmalloc.c
.for p in install unifdef
PROG_${p}_DIR=user/${p}
.endfor
PROG_install_SRCS=xinstall.c
PROG_unifdef_SRCS=unifdef.c
.for p in pr vis lam rs banner ed patch
PROG_${p}_DIR=user/${p}
.endfor
PROG_pr_SRCS=pr.c egetopt.c
PROG_vis_SRCS=vis.c foldit.c
PROG_lam_SRCS=lam.c utf8.c
PROG_rs_SRCS=rs.c utf8.c
PROG_banner_SRCS=banner.c chset.c
PROG_ed_SRCS=buf.c glbl.c io.c main.c re.c sub.c undo.c
PROG_patch_SRCS=patch.c pch.c inp.c util.c backupfile.c mkpath.c ed.c
# awk
PROG_awk_DIR=user/awk
PROG_awk_SRCS=lex.c b.c main.c parse.c tran.c lib.c run.c
PROG_awk_GEN=awkgram.tab.c proctab.c
PROG_awk_GENHDRS=${OBJDIR}/user/awk/awk.d/awkgram.tab.h
PROG_awk_CFLAGS=-I${OBJDIR}/user/awk/awk.d -DHAS_ISBLANK -DNDEBUG
PROG_awk_LIBS=m
PROG_dd_DIR=user/dd
PROG_dd_SRCS=args.c conv.c conv_tab.c dd.c misc.c position.c
PROG_dd_LIBS=util
PROG_hexdump_DIR=user/hexdump
PROG_hexdump_SRCS=conv.c display.c hexdump.c hexsyntax.c odsyntax.c parse.c
PROG_compress_DIR=user/compress
PROG_compress_SRCS=main.c zopen.c gzopen.c zipopen.c nullopen.c
PROG_compress_CFLAGS=-Ithird_party/zlib
PROG_compress_LIBS=z
# vi
PROG_vi_DIR=user/vi
PROG_vi_SRCS=vi.c ex.c lbuf.c mot.c sbuf.c ren.c dir.c syn.c reg.c led.c uc.c \
	term.c rset.c rstr.c regex.c cmd.c tag.c conf.c lsp.c json.c sys.c
# ssh
.for p in ssh sshd sftp ssh-keygen sshtest
PROG_${p}_DIR=user/ssh
PROG_${p}_SRCS=${p}.c
PROG_${p}_LIBS=ssh util crypt
.endfor
PROG_sshd_SRCS+=sftp_server.c sftp_wire.c
PROG_sftp_SRCS+=sftp_wire.c
PROG_sshtest_DIR=tests
PROG_sshtest_CFLAGS=-Iuser/ssh
.for p in ${PROGS}
PROG_${p}=${OBJDIR}/${PROG_${p}_DIR}/${p}
PROG_${p}_GENDIR=${OBJDIR}/${PROG_${p}_DIR}/${p}.d
PROG_${p}_OBJS=
.for src in ${PROG_${p}_SRCS} ${PROG_${p}_GEN}
PROG_${p}_OBJS+=${PROG_${p}_GENDIR}/${src:R}.o
.endfor
USER_BINS+=${PROG_${p}}
.endfor
.for p in basename chmod date df dirname du fnufetch fnuplug fnusvc groupadd ln powerd \
	ptytest rm syslogd userdel usermod wc
LIBS.${p}=util
.endfor
.for p in login passwd su doas useradd init chpass
LIBS.${p}=util crypt
.endfor
LIBS.moused=m util
LIBS.cksum=crypt
LIBS.fnupkg=crypt
LIBS.ping=m
LIBS.jot=m
LIBS.seq=m
LIBS.faulttest=m
LIBS.mathtest=m
IMAGES=${PRONINX_IMG} ${FS_IMG}

.SUFFIXES:
.PHONY: installer default all clean format font ci smoke qemu qemu-disk qemu-live qemu-uefi qemu-debug lldb
.MAIN: default
default: ${IMAGES} installer
all: default

${LIBRARY}: ${LIB_OBJS}
	@mkdir -p ${.TARGET:H}
	@rm -f ${.TARGET}
	${AR} rcs ${.TARGET} ${.ALLSRC}

.for h in ${HASH_HL}
${OBJDIR}/libcrypt/${h}hl.c: lib/libcrypt/helper.c ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	sed ${HASH_HL_SED_${h}} lib/libcrypt/helper.c > ${.TARGET}
${OBJDIR}/libcrypt/${h}hl.o: ${OBJDIR}/libcrypt/${h}hl.c
	${CC} ${LIB_crypt_INCS} ${USER_CFLAGS} ${LIB_crypt_CFLAGS} -c -o ${.TARGET} ${OBJDIR}/libcrypt/${h}hl.c
.endfor

.for l in ${LIBS}
${LIB_${l}}: ${LIB_${l}_OBJS}
	@mkdir -p ${.TARGET:H}
	@rm -f ${.TARGET}
	${AR} rcs ${.TARGET} ${.ALLSRC}
.for src in ${LIB_${l}_SRCS}
${OBJDIR}/lib${l}/${src:R}.o: ${src} ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${LIB_${l}_INCS} ${USER_CFLAGS} ${LIB_${l}_CFLAGS} ${src:M*.S:C/.+/${ASM_CFLAGS}/} ${src:Mlib/libc/gdtoa/*:C/.+/${DTOA_CFLAGS}/} -c -o ${.TARGET} ${src}
.endfor
.endfor

${FNU_CRT}: ${FNU_CRT_SRC} ${USER_LDSCRIPT} ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${USER_CFLAGS} ${ASM_CFLAGS} -c -o ${.TARGET} ${FNU_CRT_SRC}

.for src in ${FNU_ONLY}
${OBJDIR}/${src:R}: ${src} ${FNU_CRT} ${LIBFNU} ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${CFLAGS} ${USER_ARCH_CFLAGS} -nostdinc -I. -MT ${.TARGET} -c -o ${.TARGET}.o ${src}
	${LD} ${USER_LDFLAGS} -o ${.TARGET} ${FNU_CRT} ${.TARGET}.o -L${OBJDIR}/lib -lfnu
	${OBJDUMP} -S ${.TARGET} > ${.TARGET}.asm
.endfor

${USER_CRT}: ${USER_CRT_SRC} ${USER_LDSCRIPT} ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${USER_CFLAGS} ${ASM_CFLAGS} -c -o ${.TARGET} ${USER_CRT_SRC}
.for src in ${LIB_SRCS}
${OBJDIR}/${src:R}.o: ${src} ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${LIB_CFLAGS} -c -o ${.TARGET} ${src}
.endfor

.include "${ARCHDIR}/rules.mk"

${KERNEL}: ${KERN_OBJS} ${LWIP_OBJS} ${E1000_OBJS} ${LZ4_OBJS} ${ARCH_AUX_OBJS} ${KERN_LDSCRIPT} ${BLOBS} ${LIBRARY}
	@mkdir -p ${.TARGET:H}
	${LD} ${KERN_LDFLAGS} -T ${KERN_LDSCRIPT} -o ${.TARGET} ${KERN_OBJS} ${LWIP_OBJS} ${E1000_OBJS} ${LZ4_OBJS} ${ARCH_AUX_OBJS} ${BLOBS} ${LIBRARY}
	${OBJDUMP} -S ${.TARGET} > ${.TARGET}.asm
.for src in ${KERN_SRCS} ${KERN_ASM_SRCS} ${LWIP_SRCS} ${E1000_SRCS} ${LZ4_SRCS} ${ARCH_AUX_SRCS}
${OBJDIR}/${src:R}.o: ${src} ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${KERN_CFLAGS} ${src:Mkern/net/ix/ixgbe*.c:C/.+/-Wno-unused-parameter/} ${src:M*.S:C/.+/${ASM_CFLAGS}/} ${src:Mthird_party/lz4/*:C/.+/${LZ4_CFLAGS} ${LZ4_FRAMES}/} ${src:Mkern/hibernate.c:C/.+/${LZ4_CFLAGS}/} ${src:M${ARCH_AUX_DIR}/*:C/.+/${ARCH_AUX_CFLAGS}/} ${src:M${ARCH_AUX_DRIVER}:C/.+/${ARCH_AUX_CFLAGS}/} -fno-pic -Ikern -I${OBJDIR}/kern -Ikern/net -Ikern/storage -Ikern/usb -Ikern/net/lwip/port/include -Ithird_party/lwip/src/include -Ithird_party/e1000 -c -o ${.TARGET} ${src}
.endfor

# teken state table
${OBJDIR}/kern/teken_state.h: kern/teken_sequences kern/teken_gensequences ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	awk -f kern/teken_gensequences kern/teken_sequences > ${.TARGET}
${OBJDIR}/kern/teken.o: ${OBJDIR}/kern/teken_state.h

# yacc on the host
BYACC=${OBJDIR}/tools/yacc/yacc
BYACC_SRCS!=cd ${.CURDIR} && find tools/yacc -name '*.c' -print
${BYACC}: ${BYACC_SRCS} tools/yacc/defs.h
	@mkdir -p ${.TARGET:H}
	${CC} -std=gnu11 -Wall -Wextra -Werror -D'pledge(p,e)=0' \
	    -D'__dead=__attribute__((__noreturn__))' -o ${.TARGET} ${BYACC_SRCS}

${MKIMG}: tools/mkimg.c
	@mkdir -p ${.TARGET:H}
	${CC} -std=c11 -Wall -Wextra -Werror -o ${.TARGET} tools/mkimg.c

${FONTCVT}: tools/fontcvt.c
	@mkdir -p ${.TARGET:H}
	${CC} -std=c11 -Wall -Wextra -Werror -o ${.TARGET} tools/fontcvt.c

# kern/font_spleen.c again, from an unpacked Spleen release: bmake font SPLEEN=dir
font: ${FONTCVT}
	@test -n "${SPLEEN}" || { echo "bmake font SPLEEN=<spleen release dir>"; exit 1; }
	{ echo "Spleen `sed -n 's/^FONT_VERSION \"\(.*\)\"/\1/p' ${SPLEEN}/spleen-8x16.bdf`, https://github.com/fcambus/spleen"; \
	  echo; cat ${SPLEEN}/LICENSE; } > ${OBJDIR}/tools/spleen-license
	${FONTCVT} -l ${OBJDIR}/tools/spleen-license \
	    -w 3840 "Spleen 32x64" ${SPLEEN}/spleen-32x64.bdf \
	    -w 1920 "Spleen 16x32" ${SPLEEN}/spleen-16x32.bdf \
	    -w 961 "Spleen 12x24" ${SPLEEN}/spleen-12x24.bdf \
	    -w 0 "Spleen 8x16" ${SPLEEN}/spleen-8x16.bdf > kern/font_spleen.c

.for src in ${USER_SRCS} ${TEST_SRCS}
${OBJDIR}/${src:R}: ${src} ${USER_CRT} ${LIBS.${src:T:R}:@l@${LIB_${l}}@} ${LIBC} ${LIBFNU} ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${USER_CFLAGS} ${src:Mtests/*:C,^.*$,-I${TEST_ARCHDIR},} -MT ${.TARGET} -c -o ${.TARGET}.o ${src}
	${LD} ${USER_LDFLAGS} -o ${.TARGET} ${USER_CRT} ${.TARGET}.o -L${OBJDIR}/lib ${LIBS.${src:T:R}:@l@-l${l}@} -lc -lfnu
	${OBJDUMP} -S ${.TARGET} > ${.TARGET}.asm
.endfor

SETUID_BINS=chpass doas passwd ping su
BIN_LINKS=[=test sha224=cksum sha256=cksum sha384=cksum sha512=cksum whereis=which machine=arch uptime=w groups=id whoami=id egrep=grep fgrep=grep zgrep=grep zegrep=grep zfgrep=grep chgrp=chmod chown=chmod chflags=chmod halt=reboot hibernate=zzz adduser=useradd groupdel=groupadd groupmod=groupadd chsh=chpass chfn=chpass man=fnuman poweroff=reboot health=services smit=fnusmit tar=pax cpio=pax mkfifo=mknod ex=vi od=hexdump uncompress=compress zcat=compress gzip=compress gunzip=compress gzcat=compress fpkg=fnupkg
# names that stay in the image (everything else is a .fpkg in the local repo)
BASE_LIST=${.CURDIR}/tools/fnupkg-base.list
# built as .fpkg only — not installed in the image (fnupkg install)
REPO_ONLY_LIST=${.CURDIR}/tools/fnupkg-repo-only.list
REPO_ONLY_NAMES!=tr -d ' \t' < ${REPO_ONLY_LIST} | grep -v '^$$' | tr '\n' ' '
BASE_NAMES!=tr -d ' \t' < ${BASE_LIST} | grep -v '^$$' | tr '\n' ' '
DEMO_PKGS!=cd ${.CURDIR} && find share/fnupkg/repo -name '*.fpkg' -print 2>/dev/null
FNUPKG_REPO=${OBJDIR}/fnupkg-repo
INSTALL_BINS=
.for src in ${USER_SRCS}
INSTALL_BINS+=${OBJDIR}/install/${src:T:R}
.endfor
.for src in ${USER_SRCS}
${OBJDIR}/install/${src:T:R}: ${OBJDIR}/${src:R}
	@mkdir -p ${.TARGET:H}
	${OBJCOPY} ${OBJCOPY_STRIP} ${.ALLSRC} ${.TARGET}
.endfor
INSTALL_BINS+=${OBJDIR}/install/sh
${OBJDIR}/install/sh: ${OBJDIR}/user/sh
	@mkdir -p ${.TARGET:H}
	${OBJCOPY} ${OBJCOPY_STRIP} ${.ALLSRC} ${.TARGET}
.for p in ${PROGS:Nsshtest}
INSTALL_BINS+=${OBJDIR}/install/${p}
${OBJDIR}/install/${p}: ${PROG_${p}}
	@mkdir -p ${.TARGET:H}
	${OBJCOPY} ${OBJCOPY_STRIP} ${.ALLSRC} ${.TARGET}
.endfor
INSTALL_TESTS=
.for src in ${TEST_SRCS} ${FNU_ONLY}
INSTALL_TESTS+=${OBJDIR}/install/tests/${src:T:R}
${OBJDIR}/install/tests/${src:T:R}: ${OBJDIR}/${src:R}
	@mkdir -p ${.TARGET:H}
	${OBJCOPY} ${OBJCOPY_STRIP} ${.ALLSRC} ${.TARGET}
.endfor
INSTALL_TESTS+=${OBJDIR}/install/tests/sshtest
${OBJDIR}/install/tests/sshtest: ${PROG_sshtest}
	@mkdir -p ${.TARGET:H}
	${OBJCOPY} ${OBJCOPY_STRIP} ${.ALLSRC} ${.TARGET}

${SH_OBJ}/mknodes ${SH_OBJ}/mksyntax: ${SH_DIR}/mknodes.c ${SH_DIR}/mksyntax.c ${SH_DIR}/parser.h
	@mkdir -p ${SH_OBJ}
	${CC} -std=c11 -Wall ${HOST_BSD} -I${SH_DIR} -o ${SH_OBJ}/mknodes ${SH_DIR}/mknodes.c
	${CC} -std=c11 -Wall ${HOST_BSD} -I${SH_DIR} -o ${SH_OBJ}/mksyntax ${SH_DIR}/mksyntax.c
${SH_OBJ}/builtins.c ${SH_OBJ}/builtins.h: ${SH_DIR}/mkbuiltins ${SH_DIR}/builtins.def
	@mkdir -p ${SH_OBJ}
	cd ${SH_OBJ} && sh ${.CURDIR}/${SH_DIR}/mkbuiltins ${.CURDIR}/${SH_DIR}
${SH_OBJ}/nodes.c ${SH_OBJ}/nodes.h: ${SH_OBJ}/mknodes ${SH_DIR}/nodetypes ${SH_DIR}/nodes.c.pat
	cd ${SH_OBJ} && ./mknodes ${.CURDIR}/${SH_DIR}/nodetypes ${.CURDIR}/${SH_DIR}/nodes.c.pat
${SH_OBJ}/syntax.c ${SH_OBJ}/syntax.h: ${SH_OBJ}/mksyntax
	cd ${SH_OBJ} && ./mksyntax
${SH_OBJ}/token.h: ${SH_DIR}/mktokens
	@mkdir -p ${SH_OBJ}
	cd ${SH_OBJ} && sh ${.CURDIR}/${SH_DIR}/mktokens
.for src in ${SH_SRCS}
${SH_OBJ}/${src:R}.o: ${SH_DIR}/${src} ${SH_OBJ}/builtins.h ${SH_OBJ}/nodes.h ${SH_OBJ}/syntax.h ${SH_OBJ}/token.h ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${USER_CFLAGS} ${SH_CFLAGS} -c -o ${.TARGET} ${SH_DIR}/${src}
.endfor
.for src in ${SH_GEN}
${SH_OBJ}/${src:R}.o: ${SH_OBJ}/${src} ${SH_OBJ}/builtins.h ${SH_OBJ}/nodes.h ${SH_OBJ}/syntax.h ${SH_OBJ}/token.h ${MAKEFILE_DEP}
	${CC} ${USER_CFLAGS} ${SH_CFLAGS} -c -o ${.TARGET} ${SH_OBJ}/${src}
.endfor
.for p in ${PROGS}
.for src in ${PROG_${p}_SRCS}
${PROG_${p}_GENDIR}/${src:R}.o: ${PROG_${p}_DIR}/${src} ${PROG_${p}_GENHDRS} ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	${CC} ${USER_CFLAGS} -I${PROG_${p}_DIR} ${PROG_${p}_CFLAGS} -c -o ${.TARGET} ${PROG_${p}_DIR}/${src}
.endfor
.for src in ${PROG_${p}_GEN}
${PROG_${p}_GENDIR}/${src:R}.o: ${PROG_${p}_GENDIR}/${src} ${PROG_${p}_GENHDRS} ${MAKEFILE_DEP}
	${CC} ${USER_CFLAGS} -I${PROG_${p}_DIR} ${PROG_${p}_CFLAGS} -c -o ${.TARGET} ${PROG_${p}_GENDIR}/${src}
.endfor
${PROG_${p}}: ${PROG_${p}_OBJS} ${USER_CRT} ${PROG_${p}_LIBS:@l@${LIB_${l}}@} ${LIBC} ${LIBFNU}
	@mkdir -p ${.TARGET:H}
	${LD} ${USER_LDFLAGS} -o ${.TARGET} ${USER_CRT} ${PROG_${p}_OBJS} -L${OBJDIR}/lib ${PROG_${p}_LIBS:@l@-l${l}@} -lc -lfnu
	${OBJDUMP} -S ${.TARGET} > ${.TARGET}.asm
.endfor

AWK_GEN=${OBJDIR}/user/awk/awk.d
${AWK_GEN}/awkgram.tab.c ${AWK_GEN}/awkgram.tab.h: user/awk/awkgram.y ${BYACC}
	@mkdir -p ${AWK_GEN}
	${BYACC} -o ${AWK_GEN}/awkgram.tab.c -d user/awk/awkgram.y
${AWK_GEN}/maketab: ${AWK_GEN}/awkgram.tab.h user/awk/maketab.c
	${CC} -std=gnu11 -Wall -Wextra -Werror -I${AWK_GEN} -Iuser/awk \
	    -DHAS_ISBLANK -DNDEBUG -o ${.TARGET} user/awk/maketab.c
${AWK_GEN}/proctab.c: ${AWK_GEN}/maketab
	${AWK_GEN}/maketab ${AWK_GEN}/awkgram.tab.h > ${.TARGET}

${OBJDIR}/user/sh: ${SH_OBJS} ${USER_CRT} ${LIBC} ${LIBFNU}
	${LD} ${USER_LDFLAGS} -o ${.TARGET} ${USER_CRT} ${SH_OBJS} -L${OBJDIR}/lib -lc -lfnu
	${OBJDUMP} -S ${.TARGET} > ${.TARGET}.asm

# the system tree
# the first boot makes this account with useradd(8), in wheel for doas
FIRSTBOOT_USER?=admin
FIRSTBOOT_GECOS?=Administrator
FIRSTBOOT_HASH?=$$2b$$10$$CxFGI6QcwErxc9x7VLuCmeE9E.VOwPo3eylNejAfnHgoMWAoZ24Au
SKEL_FILES!=cd ${.CURDIR} && find etc/skel -type f -print
ROOT_TREE=${OBJDIR}/root
PRODUCT_NAME!=sed -n 's/^\#define FNU_PRODUCT_NAME "\(.*\)"$$/\1/p' inc/product.h
PRODUCT_VERSION!=sed -n 's/^\#define FNU_PRODUCT_VERSION "\(.*\)"$$/\1/p' inc/product.h
CPP_HEADERS!=cd ${.CURDIR} && find ${USER_INCROOT} ${ABI_INCROOT} ${USER_INCDIR}/machine ${ABI_INCDIR}/abi \
	-name arch -prune -o -type f -name '*.h' -print
ROOT_UUID=${OBJDIR}/root.uuid
KEYMAPS!=cd ${.CURDIR} && find share/vt/keymaps -type f -print
SMIT_MENUS!=cd ${.CURDIR} && find share/fnu/smit -type f -print
RC_FILES!=cd ${.CURDIR} && find etc/rc.d -type f -print
.include "ports/xorg/Makefile.inc"

${OBJDIR}/root.stamp: ${XORG_STAMP} tools/mkpackages.sh tools/mkrepo.sh inc/product.h ${CPP_HEADERS} ${LIB_cpp} ${INSTALL_BINS} ${INSTALL_TESTS} tests/run ${MKIMG} ${MAKEFILE_DEP} etc/filesystems etc/master.passwd etc/passwd etc/group etc/doas.conf etc/motd etc/profile etc/shrc etc/myname etc/hosts etc/shells etc/rc.conf etc/init.conf etc/users.conf etc/sysctl.conf etc/syslog.conf etc/fnupkg.conf ${RC_FILES} ${SKEL_FILES} ${KEYMAPS} ${SMIT_MENUS} share/misc/units.lib ${BASE_LIST} ${REPO_ONLY_LIST} ${DEMO_PKGS}
	rm -rf ${ROOT_TREE}
	mkdir -p ${ROOT_TREE}/usr/bin ${ROOT_TREE}/etc ${ROOT_TREE}/dev ${ROOT_TREE}/mnt ${ROOT_TREE}/data ${ROOT_TREE}/tmp
	mkdir -p ${ROOT_TREE}/var/run ${ROOT_TREE}/var/log/svc ${ROOT_TREE}/var/tmp ${ROOT_TREE}/var/empty ${ROOT_TREE}/var/db
	mkdir -p ${ROOT_TREE}/root ${ROOT_TREE}/home ${ROOT_TREE}/etc/skel
	chmod 1777 ${ROOT_TREE}/tmp ${ROOT_TREE}/var/tmp
	chmod 0555 ${ROOT_TREE}/var/empty
	chmod 0700 ${ROOT_TREE}/root
	: > ${ROOT_TREE}/var/log/wtmp
	chmod 0644 ${ROOT_TREE}/var/log/wtmp
	for b in ${INSTALL_BINS:N*/chpass:N*/doas:N*/passwd:N*/ping:N*/su}; do \
		bn=$${b##*/}; \
		case " ${REPO_ONLY_NAMES} " in *" $$bn "*) continue ;; esac; \
		install -m 0555 "$$b" ${ROOT_TREE}/usr/bin/; \
	done
	for b in ${SETUID_BINS}; do install -m 4555 "${OBJDIR}/install/$$b" ${ROOT_TREE}/usr/bin/; done
	for l in ${BIN_LINKS}; do ln ${ROOT_TREE}/usr/bin/$${l#*=} ${ROOT_TREE}/usr/bin/$${l%=*}; done
	# non-base tools ship as .fpkg AND are pre-registered so fnupkg remove works
	rm -rf ${FNUPKG_REPO}
	FNU_PKG_ARCH=${LIB_ARCH} sh ${.CURDIR}/tools/mkpackages.sh ${OBJDIR}/install ${FNUPKG_REPO} ${BASE_LIST} '${BIN_LINKS}' ${REPO_ONLY_LIST}
	sh ${.CURDIR}/tools/mkrepo.sh ${FNUPKG_REPO}
	mkdir -p ${ROOT_TREE}/usr/share/fnupkg/repo
	install -m 0644 ${FNUPKG_REPO}/*.fpkg ${FNUPKG_REPO}/index ${ROOT_TREE}/usr/share/fnupkg/repo/
	mkdir -p ${ROOT_TREE}/var/db/fnupkg/installed ${ROOT_TREE}/var/db/fnupkg/files
	# seed local index cache (repo 0 = first line of /etc/fnupkg.conf)
	mkdir -p ${ROOT_TREE}/var/db/fnupkg/repos/0
	install -m 0644 ${ROOT_TREE}/usr/share/fnupkg/repo/index ${ROOT_TREE}/var/db/fnupkg/repos/0/index
	printf '%s\n' /usr/share/fnupkg/repo > ${ROOT_TREE}/var/db/fnupkg/repos/0/base
	if [ -d ${FNUPKG_REPO}/db/installed ]; then \
		for f in ${FNUPKG_REPO}/db/installed/*; do \
			[ -f "$$f" ] && install -m 0644 "$$f" ${ROOT_TREE}/var/db/fnupkg/installed/; \
		done; \
	fi
	if [ -d ${FNUPKG_REPO}/db/files ]; then \
		for f in ${FNUPKG_REPO}/db/files/*; do \
			[ -f "$$f" ] && install -m 0644 "$$f" ${ROOT_TREE}/var/db/fnupkg/files/; \
		done; \
	fi
	mkdir -p ${ROOT_TREE}/usr/include/inc ${ROOT_TREE}/usr/lib
	for item in ${USER_INCROOT}/*; do \
		case "$$item" in */arch) continue ;; esac; \
		cp -R "$$item" ${ROOT_TREE}/usr/include/; \
	done
	cp -R ${USER_INCDIR}/machine ${ABI_INCDIR}/abi ${ROOT_TREE}/usr/include/
	for h in ${ABI_INCROOT}/*.h; do install -m 0644 "$$h" ${ROOT_TREE}/usr/include/inc/; done
	install -m 0644 ${LIB_cpp} ${ROOT_TREE}/usr/lib/
	mkdir -p ${ROOT_TREE}/usr/tests
	for b in ${INSTALL_TESTS}; do install -m 0555 "$$b" ${ROOT_TREE}/usr/tests/; done
	install -m 0555 ${.CURDIR}/tests/run ${ROOT_TREE}/usr/tests/run
	cp -Rp ${XORG_DIR}/install/. ${ROOT_TREE}/
	${MKIMG} -G > ${ROOT_UUID}
	install -m 0644 ${.CURDIR}/etc/filesystems ${.CURDIR}/etc/passwd ${.CURDIR}/etc/group ${.CURDIR}/etc/profile ${.CURDIR}/etc/shrc ${.CURDIR}/etc/myname ${.CURDIR}/etc/hosts ${.CURDIR}/etc/shells ${.CURDIR}/etc/rc.conf ${.CURDIR}/etc/init.conf ${.CURDIR}/etc/users.conf ${.CURDIR}/etc/sysctl.conf ${.CURDIR}/etc/syslog.conf ${.CURDIR}/etc/fnupkg.conf ${ROOT_TREE}/etc/
	printf '%s %s\n\n' '${PRODUCT_NAME}' '${PRODUCT_VERSION}' > ${ROOT_TREE}/etc/motd
	cat etc/motd >> ${ROOT_TREE}/etc/motd
	printf 'from=/dev/part-by-label/fnu-swap type=swap at=boot\n' >> ${ROOT_TREE}/etc/filesystems
.if defined(RV_BOOT)
	printf 'from=/dev/part-by-label/fnu-root on=/ type=ufs2 mode=rw at=boot\n' >> ${ROOT_TREE}/etc/filesystems
.else
	printf 'from=/dev/part-by-uuid/%s on=/ type=ufs2 mode=rw at=boot\n' "$$(cat ${ROOT_UUID})" >> ${ROOT_TREE}/etc/filesystems
.endif
	mkdir -p ${ROOT_TREE}/etc/rc.d
	install -m 0644 ${.CURDIR}/etc/rc.d/* ${ROOT_TREE}/etc/rc.d/
.if defined(RV_BOOT)
	sed 's|/dev/console|/dev/tty1|g' etc/rc.d/consolemouse > ${ROOT_TREE}/etc/rc.d/consolemouse
	sed 's|^step=|step=if [ -e /dev/part-by-label/fnu-swap ]; then |; /^step=/s/$$/; fi/' etc/rc.d/swap > ${ROOT_TREE}/etc/rc.d/swap
.endif
	install -m 0600 ${.CURDIR}/etc/master.passwd ${ROOT_TREE}/etc/
	install -m 0644 ${.CURDIR}/etc/skel/dot.* ${ROOT_TREE}/etc/skel/
	for f in ${.CURDIR}/etc/skel/dot.*; do install -m 0644 $$f ${ROOT_TREE}/root/.$${f##*/dot.}; done
	printf '# what the first boot does, once; the build wrote it\nuseradd -m -G wheel -c \047%s\047 -p \047%s\047 %s\n' '${FIRSTBOOT_GECOS}' '${FIRSTBOOT_HASH}' '${FIRSTBOOT_USER}' > ${ROOT_TREE}/etc/firstboot
	chmod 0600 ${ROOT_TREE}/etc/firstboot
	: > ${ROOT_TREE}/firstboot
	install -m 0640 ${.CURDIR}/etc/doas.conf ${ROOT_TREE}/etc/
	mkdir -p ${ROOT_TREE}/usr/share/vt/keymaps
	install -m 0644 ${.CURDIR}/share/vt/keymaps/*.kbd ${.CURDIR}/share/vt/keymaps/INDEX.keymaps ${ROOT_TREE}/usr/share/vt/keymaps/
	mkdir -p ${ROOT_TREE}/usr/share/misc
	install -m 0444 ${.CURDIR}/share/misc/units.lib ${ROOT_TREE}/usr/share/misc/units.lib
	mkdir -p ${ROOT_TREE}/usr/share/fnu/smit
	install -m 0644 ${.CURDIR}/share/fnu/smit/*.menu ${ROOT_TREE}/usr/share/fnu/smit/
	touch ${OBJDIR}/root.stamp
# ramdisk and root partition
# ROOT_MB is the writable fnu-root (room for packages under /usr);
# RAMDISK_MB is the fallback FNU-LIVE image on the ESP — keep it small.
ROOT_MB?=112
RAMDISK_MB?=80
SWAP_MB?=32
${FS_IMG}: ${OBJDIR}/root.stamp ${MKIMG} tools/mkufs.sh ${MAKEFILE_DEP}
	@mkdir -p ${.TARGET:H}
	sh ${.CURDIR}/tools/mkufs.sh ${MKIMG} ${.TARGET} ${RAMDISK_MB} FNU-LIVE ${ROOT_TREE}

${KERNEL_BOOT}: ${KERNEL}
	${OBJCOPY} --strip-debug ${KERNEL} ${.TARGET}

${PRONINX_IMG}: ${BOOT_INPUTS} ${KERNEL_BOOT} ${FS_IMG} ${OBJDIR}/root.stamp ${MKIMG} ${IMAGE_BUILDER} tools/mkufs.sh
	@mkdir -p ${.TARGET:H}
	ROOT_MB=${ROOT_MB} SWAP_MB=${SWAP_MB} sh ${IMAGE_BUILDER} ${MKIMG} ${.TARGET} ${IMAGE_ARGS} ${ROOT_TREE} "$$(cat ${ROOT_UUID})"
.if !defined(RV_BOOT)
installer: ${OBJDIR}/INSTALL.img
${OBJDIR}/INSTALL.img: ${PRONINX_IMG}
	@set -eu; tree=$$(mktemp -d); trap 'rm -rf "$$tree" "${.TARGET}.tmp"' EXIT; \
	cp -Rp ${ROOT_TREE}/. "$$tree"; mkdir -p "$$tree/boot"; \
	printf '%s\n' boot_install=YES boot_ramdisk=YES autoboot_delay=NO > "$$tree/boot/loader.conf"; \
	ROOT_MB=${ROOT_MB} SWAP_MB=${SWAP_MB} sh ${IMAGE_BUILDER} ${MKIMG} ${.TARGET}.tmp ${IMAGE_ARGS} "$$tree" "$$(cat ${ROOT_UUID})"; \
	mv ${.TARGET}.tmp ${.TARGET}
.endif
ci: ${IMAGES}
	test -s ${PRONINX_IMG}
	test -s ${FS_IMG}
	${MAKE} -C ${.CURDIR} smoke
clean:
	rm -f qemu.log
	rm -rf ${OBJDIR}
format:
	./format.sh
QEMU_EXTRA_OPTS?=
.if !defined(RV_BOOT)
QEMU_DISK?=${OBJDIR}/qemu-disk.img
QEMU_DISK_SIZE?=1G
QEMU_RAM?=1G
# Prefer hardware virtualization for interactive sessions. Leave explicit
# accelerator choices and the single-step debugger alone.
.if exists(/dev/kvm) && empty(QEMU_EXTRA_OPTS:M-accel*) && empty(QEMU_EXTRA_OPTS:M*accel=*) && empty(QEMU_EXTRA_OPTS:M-enable-kvm) && !make(qemu-debug)
QEMU_ACCEL_OPTS?=-accel kvm -accel tcg
.endif
QEMU_ACCEL_OPTS?=
QEMU_OPTS=${QEMU_ACCEL_OPTS} -m ${QEMU_RAM} ${QEMU_VIDEO_OPTS} ${QEMU_SMP_OPTS} ${QEMU_NET_OPTS} ${QEMU_EXTRA_OPTS}
QEMU_RUN=${QEMU} ${QEMU_OPTS} -serial mon:stdio
QEMU_TARGET_DRIVE=-drive file="${QEMU_DISK}",if=none,id=target,format=raw \
	-device nvme,drive=target,serial=target,bootindex=2

qemu: installer
	@if [ ! -e "${QEMU_DISK}" ]; then \
		qemu-img create -f raw "${QEMU_DISK}" "${QEMU_DISK_SIZE}"; \
	fi
	${QEMU_RUN} -drive file=${OBJDIR}/INSTALL.img,if=none,id=media,format=raw,snapshot=on \
		-device nvme,drive=media,serial=installer,bootindex=1 ${QEMU_TARGET_DRIVE}
qemu-disk:
	${QEMU_RUN} ${QEMU_TARGET_DRIVE}
qemu-live: ${IMAGES}
	${QEMU_RUN} -drive file=${PRONINX_IMG},index=0,media=disk,format=raw
qemu-uefi: ${IMAGES}
	sh ${UEFI_RUNNER} ${QEMU} ${PRONINX_IMG} ${QEMU_OPTS}
smoke: ${IMAGES}
	./tools/smoke-qemu.sh ${QEMU} ${PRONINX_IMG}
qemu-debug: ${IMAGES}
	${QEMU_RUN} -drive file=${PRONINX_IMG},index=0,media=disk,format=raw -gdb tcp::12345 -S
.endif
lldb: ${KERNEL}
	${LLDB} ${KERNEL} -o 'gdb-remote localhost:12345'

.sinclude "${USER_CRT:R}.d"
.sinclude "${FNU_CRT:R}.d"
.for src in ${BOOT_DEPS} ${KERN_SRCS} ${KERN_ASM_SRCS} ${LWIP_SRCS} ${E1000_SRCS} ${ZLIB_SRCS} ${ARCH_AUX_SRCS} ${LIB_SRCS} ${USER_SRCS} ${TEST_SRCS}
.sinclude "${OBJDIR}/${src:R}.d"
.endfor
.for src in ${BOOTCOMMON_SRCS}
.sinclude "${OBJDIR}/efi/${src:R}.d"
.endfor
.for l in ${LIBS}
.for src in ${LIB_${l}_SRCS}
.sinclude "${OBJDIR}/lib${l}/${src:R}.d"
.endfor
.endfor
.for src in ${SH_SRCS} ${SH_GEN}
.sinclude "${SH_OBJ}/${src:R}.d"
.endfor
.for p in ${PROGS}
.for src in ${PROG_${p}_SRCS} ${PROG_${p}_GEN}
.sinclude "${PROG_${p}_GENDIR}/${src:R}.d"
.endfor
.endfor
.for src in ${FNU_ONLY}
.sinclude "${OBJDIR}/${src:R}.d"
.endfor

.endif # PLATFORM_BUILD
