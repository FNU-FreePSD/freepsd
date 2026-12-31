OUTPUT_ARCH(riscv)
ENTRY(_start)
SECTIONS {
  . = 0x80200000;
  .text : { *(.text.boot) *(.text .text.*) }
  . = ALIGN(2M);
  text_end = .;
  etext = .;
  .rodata : {
    srodata = .;
    *(.rodata .rodata.*)
    erodata = .;
  }
  . = ALIGN(2M);
  data_start = .;
  .data : { *(.data .data.* .sdata .sdata.*) }
  .bss (NOLOAD) : ALIGN(4096) {
    bss_start = .;
    *(.bss .bss.* .sbss .sbss.* COMMON)
    . = ALIGN(16);
    bss_end = .;
    . += 32768;
    stack_top = .;
    end = .;
  }
}
