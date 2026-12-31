# Porting the FreePSD kernel

FreePSD builds the full system on x86_64. The experimental
[RISC-V port](RISCV64.md) boots a smaller system on QEMU virt.
The commands below build the x86_64 kernel and boot the full system
with two virtual CPUs.

```sh
bmake KERN_ARCH=x86_64 obj/kern/kernel
bmake CPUS=2 qemu-live
```

The default target is x86_64. Give each port its own `OBJDIR` so that
object files built from shared sources stay separate across targets.

## Shared code and port responsibilities

* Define the Clang target triple, kernel flags, linker script and assembly
  modules in `kern/arch/<port>/arch.mk`. The Makefile collects C sources
  from the selected port and from the parts of `kern` outside `kern/arch`.
  Adding a port leaves the source list for existing ports unchanged.
  The port's `rules.mk` builds trampolines and generates the interrupt
  vector table in `ARCHOBJDIR`. Use `ARCHDIR` for port sources and
  `OBJDIR` for build output.
* Shared code finds `<machine/cpu.h>` through the selected port's include
  path. `kern/mutex.c` handles lock ownership, nesting and lockup detection.
  The port supplies the CPU instructions. The compatibility header
  `kern/x86.h` remains available to code that still uses it.
* `cpu_intr_disable()` masks local interrupts and returns a nonzero value
  if they were enabled on entry. `cpu_intr_enabled()` reads the current
  state without changing it. `cpu_intr_enable()` enables interrupts.
  Only the outermost lock restores the previous interrupt state.
* `cpu_barrier()` provides a full memory and compiler barrier.
  `cpu_relax()` gives the CPU a hint in a spin loop. `cpu_counter()`
  returns a 64-bit counter reading from the current CPU. Until the
  frequency is known, `cpu_counter_hz()` returns zero and the mutex
  code limits the wait by counting iterations.

## Memory

`machine/memlayout.h` defines address ranges and the direct mapping of
physical memory. `machine/mmu.h` defines the page size and page table
format. Headers at the top level of `kern` forward legacy includes to
`machine/`.

The port's `hat.c` walks page tables, switches address spaces, maps
devices and invalidates TLB entries on local and remote CPUs.
`boot_vm.h` exposes the operations for walking the bootloader's page
tables and building a temporary mapping for hibernation resume. The
physical page allocator decides which pages to reserve and when to
release them after switching to the kernel's page tables.

`kern/uvm.c` manages memory objects, file mappings, page faults and swap.
Both ports build `kern/vm.c` to validate user addresses and copy data.
The port supplies page table operations in `machine/pte.h` and the fault
policy in `machine/uaccess.h`. Set `UACCESS_DIRECT` to 1 only when the port
provides direct access to the current address space and recovery from
copy faults. RISC-V uses the shared page walker for all copies. When replacing a physical page during `fork`, preserve
its access permissions, including the execute-disable bit. After a
protection change, restore write access lazily so that the first write
goes through the page fault handler.

## Thread context, exceptions and startup

* The port implements `kern/context.h`. It sets up a thread's initial
  stack, prepares registers for `fork`, `exec` and TLS, and saves the FPU
  and debug registers. The port defines the layout of `struct context`
  for `swtch` and provides a way to identify the current CPU. The scheduler
  uses the port to query CPU topology and notify the selected CPU.
* The port decodes exceptions, saves the fault address before a nested
  exception can overwrite it, and acknowledges hardware interrupts.
  For a system call, it enables interrupts and calls `trap_syscall`.
  On a normal return, it passes the execution mode and previous interrupt
  state to `trap_return`. Both functions live in `kern/trap.c`. After
  resolving a page fault, the handler can resume the interrupted
  instruction directly.
* Shared code uses `machine/frame.h` to read system call arguments and
  write the result. The port builds the signal frame, validates it on
  `sigreturn` and handles system call restarts. `kern/sig.c` chooses
  which signal to deliver.
* `kern/main.c` defines the startup sequence. The port implements
  `kern/platform.h`. Replace the bootloader's page tables before freeing
  their memory. Initialize interrupt controllers before enabling console
  input. Start the remaining CPUs before the second stage of allocator
  initialization. `platform_run` transfers control to the scheduler and
  never returns.

## Devices and timekeeping

In the x86_64 port, `acpi/` contains the AML interpreter and power
management code. `drivers/` contains the PS/2, UART, IDE, VGA, VESA,
video BIOS and real-time clock drivers. Shared PCI code enumerates
devices. The port reads configuration space, sets the MSI address and
routes INTx interrupts.

`kern/kclock.c` handles calendar time, clock adjustments and the monotonic
clock. The port provides the CPU counter, hardware timer interrupt and
RTC operations. Until the counter is calibrated, the kernel measures
time in system ticks.

## Bootloaders and user ABI

`KERN_ARCH` selects the directories used throughout the build.

| Variable | Contents |
| --- | --- |
| `ARCHDIR` | Kernel sources and build rules for the port |
| `TEST_ARCHDIR` | Architecture-specific test code in `tests/arch/<port>` |
| `BOOT_ARCHDIR` | Bootloaders and the `boot.mk` rules that specify image inputs |
| `ABI_INCDIR` | Definitions in `abi/` shared by the kernel and user programs |
| `USER_INCDIR` | `machine/` headers for user programs |
| `USER_ARCHDIR` | Startup code, system calls, linker script and `user.mk` |

The bootloaders share GPT handling, the UFS2 reader and the boot menu.
The UEFI loader takes its filename in `EFI/BOOT` from the build output.
Set `OVMF_CODE` and `OVMF_VARS` in the environment if your firmware files
are in a custom location.

Shared `ptrace` code checks permissions and process state. The port
provides register access, validates register values and implements
single-stepping. `machine/context.h` describes thread state. Register
and signal frame layouts must match the headers installed in
`/usr/include/abi` in the image.

## Data formats and machine operations

* Only the kernel gets `pte_t` from `machine/pte_types.h`. The port chooses
  the entry width and implements page table operations in `machine/pte.h`.
  Shared VM code still uses a pointer to the root table and treats zero
  as an empty entry. The page size must equal `1 << FNU_PAGE_SHIFT`.
* Define `LITTLE_ENDIAN`, `BIG_ENDIAN` and `BYTE_ORDER` in `machine/endian.h`. Shared headers include it through `sys/types.h`. The X.Org build asks the target compiler for the pointer size and byte order and generates its configuration headers for the selected port.
* Define the ELF header structures, flags and `elf_native()` in `abi/elf.h`.
  The x86_64 and riscv64 ports share `inc/elf64.h` and the bounds checks
  in `kern/exec_elf.h`. Each port checks its machine type and ABI flags
  before the loader builds mappings. The port's bootloaders read the kernel image independently
  of the user program loader.
* In `machine/entropy.h`, `cpu_entropy_sources()` reports the available
  hardware sources. `cpu_entropy_word()` returns a nonzero value only
  after writing a word from a hardware source. When none are available,
  shared code samples timing jitter with `cpu_counter()`.
* Set `LIB_ARCH`, the `long double` format and the libc and libm flags in
  `user.mk`. Keep the TLS layout in `lib/libc/arch/<LIB_ARCH>/tib.c` in
  sync with the linker script and `abi/tls.h`. Define libcpp's predefined
  target macros in `abi/cpp.h`. In `lib/libcrypt/arch/<LIB_ARCH>/sha2_arch.h`,
  enable only implementations built for the port. An empty header selects
  the generic implementation.
* Tests use `TEST_ARCHDIR` for instructions that trigger exceptions or
  exercise NX, addresses for `mmap` tests, code for `ptrace` tests, and
  checks for ELF and signal frame layouts. The build excludes these
  headers from the installed user system.

## Testing a port

Use a separate build directory for each port. When switching from an
older source tree layout, start with a fresh `OBJDIR` because existing
dependency files may still refer to headers that have moved.

```sh
export KERN_ARCH=x86_64
export OBJDIR="$PWD/obj/$KERN_ARCH"
bmake all
bmake smoke
bmake qemu-uefi
```

In the guest, run `clocktest`, `alarmtest`, `exectest`, `threadtest`,
`fputest`, `faulttest`, `nxtest`, `mmaptest` and `schedtest` from
`/usr/tests`. Run `fnuthreads`, `cpptest` and `mathtest` to check the
libraries. The `exectest` program checks register reads and writes and
verifies that `exec` returns `ENOEXEC` for an invalid ELF class, byte
order or machine type. To test single-stepping, run
`trace -s 2 -S /usr/bin/true`.

## Remaining dependencies

A new port needs its own machine operations, bootloader, image layout
and emulator settings. Selecting an ELF format at build time does not
provide binary compatibility with another ABI. For a 32-bit target,
review system call and address types separately.
