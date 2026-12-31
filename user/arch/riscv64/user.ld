OUTPUT_FORMAT("elf64-littleriscv")
OUTPUT_ARCH(riscv)
ENTRY(_start)
SECTIONS {
  . = 0x400000;
  .text : {
    *(.text.start)
    *(.text .text.*)
  }
  .rodata : {
    *(.rodata .rodata.*)
    *(.srodata .srodata.*)
  }
  PROVIDE(etext = .);
  . = ALIGN(0x1000);
  .data : {
    *(.data .data.*)
    *(.sdata .sdata.*)
  }
  PROVIDE(edata = .);
  .tdata : {
    PROVIDE(__tls_start = .);
    *(.tdata .tdata.*)
    PROVIDE(__tdata_end = .);
  }
  .tbss : {
    *(.tbss .tbss.*)
    *(.tcommon)
    PROVIDE(__tls_end = .);
  }
  PROVIDE(__tls_align = MAX(ALIGNOF(.tdata), ALIGNOF(.tbss)));
  .bss : {
    *(.bss .bss.*)
    *(.sbss .sbss.*)
    *(COMMON)
  }
  PROVIDE(end = .);
  /DISCARD/ : {
    *(.eh_frame .comment)
  }
}
