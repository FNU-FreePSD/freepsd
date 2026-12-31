# FreePSD on RISC-V

The riscv64 port runs on QEMU virt with OpenSBI. The shared kernel,
libraries, shell, service supervisor and user programs build for the
RV64IMAFDC instruction set with the LP64 calling convention.

## Build and run

Use the host dependencies listed in the main README, including the
X11 build tools. Install QEMU's RISC-V system emulator, OpenSBI and
`sfdisk` (the `fdisk` package on Ubuntu). Build the bundled makefs first.

```sh
make -C makefs USE_HAMMER2=0
bmake -j8 KERN_ARCH=riscv64 all
bmake KERN_ARCH=riscv64 qemu
```

The default build directory is `obj/riscv64`. Pass the same `OBJDIR`
to each bmake invocation when using another directory. The kernel ELF
includes the live UFS2 filesystem. Changes to the live root disappear
after shutdown. The default VM has two harts and 256 MiB RAM.

```sh
bmake KERN_ARCH=riscv64 CPUS=4 RV_RAM=384M qemu-gui
bmake KERN_ARCH=riscv64 RV_DISK=experiment.img RV_SWAP_MB=128 qemu-disk
```

The serial login is on ttyu0. The graphical console accepts a VirtIO
keyboard. The evaluation credentials are `root` / `root`. Use an isolated
test environment. The default network uses QEMU user networking with
no forwarded ports. The guest requests an IPv4 lease automatically.
Use `RV_NET=` to omit the NIC or override `RV_NET`, `RV_GPU` and
`RV_INPUT` with QEMU arguments. To see the persistent disk's graphical
console, pass `RV_DISPLAY="-display gtk -serial mon:stdio"` to
`qemu-disk`.

The common init starts services and login sessions. After login, try
these commands in the system shell.

```sh
uname -a
id
ps
echo 'hello from FreePSD' | tr a-z A-Z
/usr/tests/pipetest
/usr/tests/inettest
swapctl -s
poweroff
```

## X11

Log in to the graphical terminal with `qemu-gui`. Run `startx xcheck`
to check the X server, pointer and button events. Clicking inside the
test window changes its color. The serial terminal remains available
for diagnostics. For the standard desktop, run `startx`. See the X11
section of the main README for client selection and security limits.

## Persistent storage

The default persistent disk is `freepsd-riscv64.img` in the project
directory. Choose another filename with `RV_DISK`. On first use the
launcher creates a GPT with a UFS2 partition seeded from the build
and a 64 MiB swap partition. The labels are `fnu-root` and `fnu-swap`.
The swap service activates the latter through the common filesystem
table. Use `RV_SWAP_MB=0` for a new unpartitioned UFS2 disk. The live
RAM image has no swap device.

An existing disk is opened for guest writes. The launcher never
repartitions it or updates its installed programs. Older raw UFS2 disks
can still boot. Choose a new filename to get a new user environment or
change the swap size. Use `poweroff` before closing QEMU.

## Checks

```sh
bmake -j8 KERN_ARCH=riscv64 smoke
RV_STRESS_SWAP=1 bmake KERN_ARCH=riscv64 smoke-disk
```

The tests use disposable images and expect the default devices and
evaluation login. They check Device Tree parsing, CPU count, DHCP,
GPU initialization, shell pipelines, pipes, sockets, shutdown and
persistence across two QEMU launches. The optional stress test runs
two workers that dirty more pages than fit in free memory, then checks
the data after page-in. Use `smoke-ram` or `smoke-fdt` for a subset.

## Architecture and limits

OpenSBI passes the boot hart ID in a0 and the flattened Device Tree
in a1. Startup copies the RAM range, timebase, enabled harts, PLIC
context and VirtIO resources before the allocator can reuse the blob.
SBI HSM starts secondary harts. Each runs the shared scheduler with a
private supervisor stack, kernel tp and timer. SBI IPIs wake idle CPUs
and RFENCE synchronizes translations and instruction caches. The Sv39
backend uses 4 KiB user pages and reserves the first GiB of virtual
address space for userspace.

VirtIO MMIO connects the block device, Ethernet interface, 2D GPU and
input devices. The disk uses one serialized queue and PLIC completion
interrupts. The network driver passes frames to the common lwIP stack.
The graphics driver uses the shared framebuffer and console. GPU control
requests poll for completion. The serial console uses legacy SBI calls.

The target assumes a flat QEMU virt bus, a PLIC, 1–16 enabled harts with
IDs below 64 and one RAM bank at the kernel's link-time physical base.
The first 2 MiB are reserved for firmware. The parser accepts up to
1 GiB RAM in 2 MiB increments, a v17 tree up to 2 MiB and 16 VirtIO slots.
The full live image needs substantially more memory than the parser's
64 MiB minimum. The target supports one disk and one NIC. PCI, ptrace,
hibernation and the x86 installation workflow remain unavailable.
