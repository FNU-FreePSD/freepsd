# OpenProninx

FreePSD also has an experimental [RISC-V port for QEMU virt](doc/RISCV64.md).
Run `bmake KERN_ARCH=riscv64 qemu` for a temporary RAM disk or
`bmake KERN_ARCH=riscv64 qemu-disk` for persistent UFS2 storage.
For guided installation use `qemu-install` with a new `RV_DISK`, then use
`qemu-installed` with the same disk to boot its kernel through pflash.
Use `qemu-gui` for the graphical console. Set `CPUS=4 RV_RAM=384M` to run four harts.
The full system and installer instructions below apply to x86_64.

```
WARNING (Linux builds): do not use the `makefs` from Debian/Ubuntu (package makefs, 20190105).
It writes the UFS2 superblock at 8 KiB instead of 64 KiB, so the build fails with
mkimg: not UFS2, and even if forced through, the bootloader rejects the image.
Build makefs from source (we used a FreeBSD/DragonFly-derived port: https://github.com/kusumi/makefs) and put it before `/usr/sbin` in `PATH`. Verify the result:
 od -A d -t x1 -j $((65536+1372)) -N 4 obj/fs.img   # expected: 19 01 54 19
```
**OpenProninx** is a free and independent operating system distributed under the **BSD 3-Clause License**.

OpenProninx originated from **PRONINX**, an earlier operating system created by the same developer as part of Pronin Software Distribution. PRONINX was originally based on the **xv6** kernel, specifically its **x86_64 port**.

OpenProninx is no longer an educational operating system based on xv6. It has evolved into a standalone operating system with its own kernel subsystems, userspace, drivers, networking, storage, and graphics (framebuffer) support.

---

## FNU — FNU is Not Unix

**FNU (FNU is Not Unix)** is a collection of free, **GPL-free userspace software** developed specifically for OpenProninx.

It includes system software such as:

* `init`
* **Proninx Shell**
* other userspace utilities and components

FNU provides the software required by OpenProninx rather than attempting to reproduce an existing Unix userspace.

---

## What FNU Is Not

### FNU is not an operating system

The operating system is **OpenProninx**.

FNU is the userspace software developed for it.

### FNU is not a GNU replacement

FNU is not intended to reimplement:

* `bash`
* `coreutils`
* `glibc`
* or the GNU userspace as a whole

The goal is to provide the software specifically required by OpenProninx.

### FNU is not a compatibility layer

FNU software is written for **OpenProninx**. It is not intended to run on Linux or other operating systems.

---

## Licensing

All FNU components are distributed under the **BSD 3-Clause License**, the same license used by OpenProninx.

No FNU component will depend on code distributed under the **GPL** or **LGPL**.

This licensing policy is intentional and applies to the project as a whole.

---

## Documentation

* [`doc/ABI.md`](doc/ABI.md): System call ABI reference — stable core ABI (frozen numbers and signatures) and experimental subsystems.
* [`doc/DRIVERS.md`](doc/DRIVERS.md): Driver framework architecture, lifecycle, and driver development guide.
* [`doc/SMP.md`](doc/SMP.md): 64-bit Symmetrical Multiprocessing boot sequence and topology.
* [`doc/CPP.md`](doc/CPP.md) describes the C preprocessor and token API.
* [`doc/NETWORK.md`](doc/NETWORK.md): Network stack integration, supported NICs, and socket capabilities.
* [`doc/STORAGE.md`](doc/STORAGE.md): Filesystem layouts, UFS2 volume management, and IDE drivers.
* [`doc/VIDEO.md`](doc/VIDEO.md): VBE framebuffer configuration and graphics subsystem.
* [`doc/UFS2_WRITE.md`](doc/UFS2_WRITE.md): UFS2 write support.
* [`doc/THIRD_PARTY_NOTICES.md`](doc/THIRD_PARTY_NOTICES.md): Third-party software and license notices.
* [`doc/ACPI.md`](doc/ACPI.md): ACPI, sleep, hibernation and the TPM.
* [`doc/INIT.md`](doc/INIT.md): init, the service supervisor and boot steps.
* [`doc/SMIT.md`](doc/SMIT.md): `fnusmit`, the menu over the system's tools, and its menu file format.
* [`SECURITY.md`](SECURITY.md): what the development image does and does not protect.

---

## Quick Start

### Build an image

```sh
bmake
```

### Install on a disk

The default `bmake` builds both `obj/PRONINX.img` for direct boot and
`obj/INSTALL.img` for installation. Boot `obj/INSTALL.img` from
USB or as the first QEMU disk. It starts the installer from a RAM disk
and needs a separate target disk at least as large as the image.

The compact images reserve 112 MiB for the writable root, 80 MiB for
the fallback RAM disk and 32 MiB for swap. For more packages or hibernation,
increase the corresponding sizes at build time. Hibernation needs more
swap than the memory in use. For example, to recreate the larger layout in a fresh build directory, run
`bmake OBJDIR=obj-large ROOT_MB=256 RAMDISK_MB=96 SWAP_MB=256`.

The welcome screen offers **Start installation**, **Exit to shell** and
**Reboot**. Start installation opens the guided whole-disk installer.
Use the arrow keys, Enter, Tab and Escape. Choose a disk, set a hostname
and enter a root password. The default **Easy install** skips the network
questions and uses automatic DHCP when available. It works offline.
Choose **Custom install** to select a network interface and configure
IPv4. Static configuration requires an address, subnet mask, router and
DNS server.

**Confirming installation overwrites the selected disk.** The installer
copies and verifies the image, assigns new disk and filesystem IDs, and
configures the installed system. The root and swap sizes come from the
build. Extra space stays unallocated. Remove the installation medium
before booting the target. The installed system uses your root password,
skips the evaluation administrator account and leaves SSH disabled.

### Run with QEMU

To build and launch the installer in QEMU:

```sh
bmake qemu
```

The first run creates a 1 GiB virtual disk at `obj/qemu-disk.img`.
Later runs reuse it. **Start installation** lets you select the installation
mode and confirm erasing that disk. After installation, close QEMU and run
`bmake qemu-disk` to boot the installed system without the installation
medium. Use `bmake qemu-live` to run the evaluation image directly.

### Requirements

* `bmake`
* `clang`, `lld` and the LLVM binutils
* `makefs` from FreeBSD or NetBSD (it builds on Linux)
* QEMU and `qemu-img` (for `bmake qemu`)

### Accounts

The evaluation image `obj/PRONINX.img` has `root` with the password `root`. The first boot adds `admin`
with the password `admin`, in `wheel`, so `doas` works. Change both with
`passwd` on any machine that is not a throwaway.

### Writing a USB stick

```sh
dd if=obj/PRONINX.img of=/dev/sdX bs=4M conv=fsync
```

The same image boots from a BIOS and from UEFI.

---

## Local X.Org session (experimental)

X.Org ships with the installer, the installed system and the live image.
Use `bmake qemu` to install or `bmake qemu-live` to try the live system.
In addition to the base build tools, install Python 3,
curl, tar, xz, patch, bdftopcf, xkbcomp, XKB data and X11 protocol, Xtrans,
Xlib headers (Debian packages `xfonts-utils x11-xkb-utils xkb-data
x11proto-dev xtrans-dev libx11-dev`).
The first build downloads the archives listed in `ports/xorg/sources` and
checks their SHA-256 hashes. The cache is in `$XDG_CACHE_HOME/openproninx/xorg` (default `~/.cache/openproninx/xorg`).

Log in on the graphical console as `root` (use your installation password
or `root` on the live image) and run
`startx`. This launches TinyWM and `fnuterm`, an X11 terminal using the
console's BSD teken emulator and a pseudoterminal running `/usr/bin/sh`.
Use the mouse wheel to scroll terminal history.
Click **+** or press Alt+Enter to open another terminal. Click a window to
focus it, drag its title bar to move it, or hold Alt and drag with the right
mouse button to resize it. Alt+F1 raises the window under the pointer.
Click **x** or type `exit` to close a terminal. Closing the first terminal
ends the session.

Use `startx /path/to/client` to run a different foreground X11 client.
Use `startx xcheck` for the color test.

The port builds X.Org Server 21.1.16 with an adapted hw/vfb backend that
displays directly on one 32-bit console. It uses software rendering, a US
keyboard map and local Unix sockets. The build reads the pointer size and
byte order from the target compiler, so the port does not depend on the
architecture. There is no desktop environment, GLX or accelerated GPU
driver. Use this root session only in an isolated test environment with
trusted clients.

## System guides

* [Networking and Android USB tethering](doc/NETWORK.md)
* [Package management and rollback](doc/FNUPKG.md)

## License

OpenProninx and FNU are distributed under the **BSD 3-Clause License**.

Copyright © 2026 OpenProninx Contributions
