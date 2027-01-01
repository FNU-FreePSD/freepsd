OUTPUT_ARCH(riscv)
ENTRY(flash_start)
SECTIONS {
  . = 0x20000000;
  .text : { *(.text.flash) *(.text .text.*) }
  .rodata : { *(.rodata .rodata.* .srodata.*) }
  .data : { *(.data .data.* .sdata .sdata.*) }
  ASSERT(SIZEOF(.data) == 0, "flash loader requires initialized RAM")
  . = 0x80100000;
  .bss (NOLOAD) : {
    scratch = .;
    *(.bss .bss.* .sbss .sbss.* COMMON)
    . = ALIGN(16);
    scratch_end = .;
    . += 32768;
    flash_stack = .;
  }
  ASSERT(flash_stack <= 0x80200000, "loader overlaps kernel")
}
