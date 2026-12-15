ENTRY(_start)
SECTIONS
{
  . = 0x400000;
  .text : {
    *(.text.unlikely .text.*_unlikely .text.*)
    *(.text)
    *(.init)
    *(.fini)
  }
  .rodata : {
    *(.rodata .rodata.*)
    *(.data.rel.ro .data.rel.ro.*)
  }
  .init_array : {
    KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*)))
    KEEP(*(.init_array))
  }
  .fini_array : {
    KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*)))
    KEEP(*(.fini_array))
  }
  . = ALIGN(4096);
  .data : {
    *(.data .data.* .sdata)
  }
  .bss : {
    *(.bss .bss.* .sbss COMMON)
  }
  /DISCARD/ : {
    *(.comment)
    *(.note*)
    *(.eh_frame)
  }
}
