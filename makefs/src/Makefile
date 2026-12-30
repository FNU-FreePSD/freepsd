SUBDIRS:=	\
	usr.sbin/makefs \
	usr.sbin/makefs/cd9660 \
	usr.sbin/makefs/ffs \
	usr.sbin/makefs/msdos \
	usr.sbin/mtree \
	sbin/fsck \
	sbin/newfs_msdos \
	sys/kern \
	sys/ufs/ffs \
	contrib/mknod \
	contrib/mtree

UNAME:=$(shell uname -s)
ifeq ($(UNAME), Linux)
	SUBDIRS+=	\
		contrib/libc-pwcache \
		contrib/libc-vis \
		lib/libc/gen \
		lib/libc/string \
		lib/libutil
endif
ifeq ($(UNAME), CYGWIN_NT-10.0)
	SUBDIRS+=	\
		contrib/libc-pwcache \
		contrib/libc-vis \
		lib/libc/gen \
		lib/libc/string \
		lib/libutil
endif
ifeq ($(UNAME), NetBSD)
	SUBDIRS+=	lib/libc/gen
else
	SUBDIRS+=	lib/libnetbsd
endif
ifeq ($(UNAME), OpenBSD)
	SUBDIRS+=	contrib/libc-vis
endif

BINDIRS:=usr.sbin/makefs

# HAMMER2 enabled by default
export USE_HAMMER2	?= 1
ifeq ($(USE_HAMMER2), 1)
	SUBDIRS+=	\
		usr.sbin/makefs/hammer2 \
		usr.sbin/makefs/hammer2/zlib \
		sbin/hammer2 \
		sbin/newfs_hammer2 \
		sys/libkern \
		sys/vfs/hammer2/xxhash
endif

.PHONY: all clean $(SUBDIRS) $(BINDIRS)

all: $(SUBDIRS)
	if [ ! -e ./makefs ]; then \
		ln -s usr.sbin/makefs/makefs ./makefs; \
	fi
	if [ ! -e ./mtree ]; then \
		ln -s usr.sbin/mtree/mtree ./mtree; \
	fi
$(SUBDIRS):
	$(MAKE) -C $@
LIBDIRS:=$(filter-out usr.sbin/makefs usr.sbin/mtree,$(SUBDIRS))
usr.sbin/makefs usr.sbin/mtree: $(LIBDIRS)
clean:
	if [ -e ./makefs ]; then \
		rm ./makefs; \
	fi
	if [ -e ./mtree ]; then \
		rm ./mtree; \
	fi
	for dir in $(SUBDIRS); do \
		$(MAKE) -C $$dir $@; \
	done
install:
	for dir in $(BINDIRS); do \
		$(MAKE) -C $$dir $@; \
	done
uninstall:
	for dir in $(BINDIRS); do \
		$(MAKE) -C $$dir $@; \
	done
