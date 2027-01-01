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

## Guided installation

Use a new disk name. The launcher refuses to overwrite an existing target.

```sh
bmake -j8 KERN_ARCH=riscv64 RV_DISK=installed.img qemu-install
bmake KERN_ARCH=riscv64 RV_DISK=installed.img qemu-installed
```

The first command starts the shared installer on the serial console. Choose
a disk, hostname and root password, confirm the installation and power off.
The installer copies and verifies a GPT image, regenerates partition and
filesystem IDs, and writes the installed configuration. The second command
boots that disk without a host kernel argument. OpenSBI starts the
FreePSD supervisor loader from a read-only pflash bank. The loader
discovers a modern VirtIO MMIO disk from the Device Tree, checks the
GPT and kernel CRCs, loads the flat kernel from `fnu-boot`, resets the
disk queue and passes the original hart ID and FDT to the kernel.
CRCs detect corruption and do not authenticate the image.

`installer` builds the installation ELF, boot partition and flash loader
without launching QEMU. The installer uses `RV_INSTALL_RAM` (768 MiB by
default) and requires a positive `RV_SWAP_MB`. Use a separate `OBJDIR`
when changing image sizes. `qemu-installed` requires a disk created with
this installer. Earlier two-partition disks still work with `qemu-disk`.
Rebuilding the host kernel leaves the installed kernel unchanged.

## Native hibernation

```sh
bmake KERN_ARCH=riscv64 RV_RAM=384M RV_DISK=sleep.img qemu-disk
```

Run `hibernate` as root. The kernel freezes processes, drains disk I/O,
parks secondary harts through SBI HSM and saves a compressed image to
the swap partition. After power-off, repeat the same host command to
resume the shell. Keep the disk private and trusted. Do not mount it
elsewhere or change the kernel, memory, hart layout or devices between
runs. OpenSBI can select a different boot hart on restart. The image is
consumed once. A rejected image leads to a normal boot.

Use the default VirtIO devices and at least 384 MiB for this test.
The kernel requires a reserved scratch region and enough contiguous
swap space. PCI devices must have suspend and resume callbacks. PCI
configuration and interrupt routes are restored before the drivers resume.
A NIC can take a few seconds to renegotiate its link. External connections
can time out while the machine is off.

## PCI and debugging

The QEMU virt host bridge uses ECAM configuration space, a 32-bit MMIO
window and shared INTx interrupts routed by the PLIC. To try the common
e1000 driver, replace the virtual NIC with the following command.

```sh
bmake KERN_ARCH=riscv64 RV_NET='-netdev user,id=rvnet -device e1000,netdev=rvnet' qemu
```

The VMXNET3 driver from OpenProninx 0.2.7 also works on this bus.
Replace `e1000` with `vmxnet3` in the same command.

To enable MSI and MSI-X, select an APLIC with supervisor IMSIC files.
The default PLIC configuration continues to use INTx.

```sh
bmake KERN_ARCH=riscv64 RV_MACHINE=virt,aia=aplic-imsic \
  RV_NET='-netdev user,id=rvnet -device vmxnet3,netdev=rvnet' \
  QEMU_EXTRA_OPTS='-device qemu-xhci' qemu
bmake KERN_ARCH=riscv64 \
  RV_NET='-netdev user,id=rvnet -device pcie-pci-bridge,id=br -device e1000,bus=br,addr=1,netdev=rvnet' qemu
```

The debugger supports general and floating-point registers, memory
access, syscall tracing and software single stepping. Try
`trace -s 64 /usr/bin/true`. Stepping uses a temporary compressed
breakpoint on private, non-writable executable text. It rejects
multithreaded targets and overlapping instruction destinations.
Hardware triggers use the [SBI DBTR extension](https://docs.riscv.org/reference/sbi/ext-debug-triggers.html).
The tested firmware is OpenSBI 1.7 built for the generic platform with
`CONFIG_SBI_ECALL_DBTR=y`. Set `RV_BIOS` to the firmware's `fw_dynamic.bin`.
For example, with `OPENSBI` pointing to an OpenSBI source checkout:

```sh
make -C "$OPENSBI" PLATFORM=generic LLVM=1
export RV_BIOS="$OPENSBI/build/platform/generic/firmware/fw_dynamic.bin"
bmake KERN_ARCH=riscv64 qemu
```

The RISC-V ptrace ABI provides a single-use user-mode trigger per traced
thread. In `PT_SETDBREGS`, `dr[0]` selects the exact address and `dr[1]`
selects execution, load, store or load/store. `PT_GETDBREGS` reports the
last hit in `dr[2]`. Re-arm after a hit. `trace -b ADDR` watches stores.
Without DBTR the register requests return `EOPNOTSUPP`. No software
breakpoint substitutes for a hardware trigger.

## Checks

```sh
bmake -j8 KERN_ARCH=riscv64 smoke
RV_STRESS_SWAP=1 bmake KERN_ARCH=riscv64 smoke-disk
bmake KERN_ARCH=riscv64 smoke-pci smoke-install smoke-hibernate
```

The tests use disposable images and expect the default devices and
evaluation login. They check Device Tree parsing, CPU count, DHCP,
GPU initialization, shell pipelines, pipes, sockets, shutdown and
persistence across two QEMU launches. The optional stress test runs
two workers that dirty more pages than fit in free memory, then checks
the data after page-in. Use `smoke-ram` or `smoke-fdt` for a subset.

The last two tests require Python 3 and pexpect. They use temporary
disks. The installer test logs in with the chosen password and checks
the hostname, then resumes the installed kernel through pflash. The
hibernation test steps through a process, powers off
and checks shell state, disk access and networking after a fresh launch.

The following extended checks use the same test runner. For the last
command, set `RV_BIOS` as described above.

```sh
out=$(bmake KERN_ARCH=riscv64 -v OBJDIR)
python3 tools/test-riscv64.py "$out/fs.img" "$out/kern/kernel.disk" \
  --cpus 2 --nic e1000 --bridge
python3 tools/test-riscv64.py "$out/fs.img" "$out/kern/kernel.disk" \
  --cpus 2 --machine virt,aia=aplic-imsic --nic vmxnet3 --xhci \
  --bios "$RV_BIOS" --dbtr
```

## Architecture and limits

OpenSBI passes the boot hart ID in a0 and the flattened Device Tree
in a1. Startup copies the RAM range, timebase, enabled harts, interrupt controller
context and VirtIO resources before the allocator can reuse the blob.
SBI HSM starts secondary harts. Each runs the shared scheduler with a
private supervisor stack, kernel tp and timer. SBI IPIs wake idle CPUs
and RFENCE synchronizes translations and instruction caches. The Sv39
backend uses 4 KiB user pages and reserves the first GiB of virtual
address space for userspace.

VirtIO MMIO connects the block device, Ethernet interface, 2D GPU and
input devices. The disk uses one serialized queue and device completion
interrupts. The network driver passes frames to the common lwIP stack.
The graphics driver uses the shared framebuffer and console. GPU control
requests poll for completion. The serial console uses legacy SBI calls.

The target assumes QEMU virt with PLIC or APLIC plus IMSIC, 1–16 harts with
IDs below 64 and one RAM bank at the kernel's link-time physical base.
The first 2 MiB are reserved for firmware. The parser accepts up to
1 GiB RAM in 2 MiB increments, a v17 tree up to 2 MiB and 16 VirtIO slots.
The full live image needs substantially more memory than the parser's
64 MiB minimum. The MMIO drivers support one disk and one NIC.
PCI enumeration supports up to eight levels of type-1 bridges and uses
the virt 32-bit memory window. Port I/O, hot-plug resource reallocation,
multiple PCI segments and per-queue MSI-X allocation are outside this
implementation. MSI and MSI-X target the boot hart.
