# FNU/FreePSD

FreePSD is the experimental branch of [OpenProninx](https://github.com/VyacheslavKTZR/openproninx).
We use it to bring the system to new processors and to try changes that
might never belong in the main tree. Once a port works here, the goal is
to take the proven parts back upstream.

**Current build: `0.2.7-test` · FNU 1.3.** This tree includes OpenProninx
0.2.7. FreePSD has no release schedule. Expect interfaces and disk layouts
to change between builds.

| Target | Status | Where to start |
| --- | --- | --- |
| RISC-V 64-bit | Working experimental port on QEMU `virt` with OpenSBI | [RISC-V guide](doc/RISCV64.md) |
| x86_64 | Reference platform, BIOS and UEFI | [x86_64 in QEMU](#x86_64-in-qemu) |
| ARM64, PowerPC | Planned for exploration in 2027 | [Porting guide](doc/PORTING.md) |

## What runs on RISC-V?

The port uses the same scheduler, UVM, VFS and FNU userspace as x86_64.
You can install it on a virtual disk, boot the installed kernel from GPT,
run X.Org and resume a shell after the VM has powered off.

* **Hardware discovery** uses the Device Tree. OpenSBI starts secondary
  harts. PCI bridges support INTx routing, with MSI and MSI-X on APLIC/IMSIC.
* **Debugging** includes `ptrace`, software single stepping and hardware
  execution, load and store triggers through firmware with SBI DBTR.
* **Storage** uses VirtIO block, UFS2 and swap. Native hibernation saves
  the kernel image to swap and restores device state on the next boot.

These configurations have been tested in QEMU. For firmware requirements,
PCI limits and hardware trigger tests, see [FreePSD on RISC-V](doc/RISCV64.md).

## Build prerequisites

On a Linux host, install Git, Make, `bmake`, Clang, LLD, LLVM binutils,
Python 3, curl, tar, xz and patch. Install the QEMU system emulator for
your target and `qemu-img`. RISC-V also needs OpenSBI and `sfdisk`.
The installation and hibernation tests use Python's `pexpect`.

The X.Org build needs `bdftopcf`, `xkbcomp`, XKB data and the X11 protocol,
Xtrans and Xlib headers. On Debian these come from `xfonts-utils`,
`x11-xkb-utils`, `xkb-data`, `x11proto-dev`, `xtrans-dev` and `libx11-dev`.
The first build downloads the archives in [ports/xorg/sources](ports/xorg/sources)
and checks their SHA-256 hashes.

Clone the tree and build the bundled filesystem tool once.

```sh
git clone https://github.com/FNU-FreePSD/freepsd.git
cd freepsd
make -C makefs USE_HAMMER2=0
```

Use a separate `OBJDIR` for each architecture or image layout. The defaults
are `obj/riscv64` and `obj` for x86_64. If you override `OBJDIR`, pass the
same value to every command for that build.

## RISC-V in QEMU

```sh
bmake -j8 KERN_ARCH=riscv64 all
bmake KERN_ARCH=riscv64 qemu
```

Log in on the serial console as `root` with password `root`. The live
filesystem is in RAM. Run `poweroff` to exit. To keep changes without
running the installer, use `bmake KERN_ARCH=riscv64 qemu-disk`. It seeds a
disk on first use and loads the kernel from the host.

### Install and boot from disk

Choose a new filename. The installer asks for a hostname and a root
password. **Confirming installation erases the selected guest disk.**
Power off after installation, then run the second command.

```sh
bmake KERN_ARCH=riscv64 RV_DISK=installed.img qemu-install
bmake KERN_ARCH=riscv64 RV_DISK=installed.img RV_RAM=384M qemu-installed
```

OpenSBI starts the FreePSD pflash loader, which reads the kernel from
`fnu-boot`. QEMU needs no `-kernel` argument. Rebuilding the host kernel
leaves this disk unchanged. Older two-partition images use `qemu-disk`.

To test native hibernation, run `hibernate` as root. After shutdown, repeat
the same `qemu-installed` command with the same disk and machine settings.
Keep the disk private and untouched between boots.

## x86_64 in QEMU

```sh
bmake -j8
bmake qemu-live
```

The build retains the upstream image names. `obj/PRONINX.img` is the
evaluation image and `obj/INSTALL.img` starts the installer. Use
`bmake qemu-uefi` to try UEFI boot.

On x86_64, **`bmake qemu` starts the installer**. It creates a 1 GiB
target at `obj/qemu-disk.img` on first use and reuses it on later runs.
Check the target before confirming. Easy install uses DHCP when available.
Custom install accepts a static IPv4 configuration. After shutdown, use
`bmake qemu-disk` to boot the installed system.

The default x86_64 layout reserves 112 MiB for root, 80 MiB for the
fallback RAM disk and 32 MiB for swap. For a larger image, try
`bmake OBJDIR=obj-large ROOT_MB=256 RAMDISK_MB=96 SWAP_MB=256`.

## Accounts and graphics

Use evaluation images only in an isolated environment. They have known
credentials (`root` / `root` and, after first boot, `admin` / `admin`).
Guided installation uses your chosen root password, skips the evaluation
administrator and leaves SSH disabled. Read [SECURITY.md](SECURITY.md)
before connecting a guest to a network.

For graphics on RISC-V, run `bmake KERN_ARCH=riscv64 RV_RAM=384M qemu-gui`.
From the guest's graphical console, run `startx xcheck` to test the display
or `startx` to launch TinyWM and `fnuterm`. Alt+Enter opens another terminal.
Closing the first terminal ends the session. X.Org uses software rendering
and local sockets. Only use trusted clients in this root session.

## Run the checks

```sh
bmake KERN_ARCH=riscv64 smoke smoke-pci
bmake KERN_ARCH=riscv64 smoke-install smoke-hibernate
RV_STRESS_SWAP=1 bmake KERN_ARCH=riscv64 smoke-disk
bmake smoke
```

The RISC-V tests cover the Device Tree, live boot, disk persistence,
debugging, networking, installation and resume. The last command tests
x86_64. See the [extended RISC-V checks](doc/RISCV64.md#checks) for
PCI bridges, MSI/MSI-X and firmware triggers.

## Working on FreePSD

Start with the [porting guide](doc/PORTING.md). Keep machine-specific code
in the architecture directories and share the kernel and userspace wherever
possible. When reporting a regression, include the build revision, target,
QEMU command, firmware version and serial output.

| Area | Guides |
| --- | --- |
| Kernel | [ABI](doc/ABI.md), [SMP](doc/SMP.md), [drivers](doc/DRIVERS.md), [ACPI](doc/ACPI.md) |
| Devices and filesystems | [Networking](doc/NETWORK.md), [video](doc/VIDEO.md), [storage](doc/STORAGE.md), [UFS2 writes](doc/UFS2_WRITE.md) |
| FNU userspace | [Init](doc/INIT.md), [packages](doc/FNUPKG.md), [system management](doc/SMIT.md), [C preprocessor](doc/CPP.md) |

FNU stands for *FNU is Not Unix*. It provides the libraries, tools and
programs that run on the kernel.

## License

FreePSD uses the [BSD 3-Clause License](LICENSE). See the
[third-party notices](doc/THIRD_PARTY_NOTICES.md) for bundled components.
