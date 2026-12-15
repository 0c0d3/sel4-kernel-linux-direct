ENTRY(_start)
SECTIONS
{
  . = 0x400000;
  .text : {
    *(.text.unlikely .text.*_unlikely .text.*)
    *(.init)
    *(.fini)
  }
  .rodata : {
    *(.rodata .rodata.*)
  }
  .eh_frame : { *(.eh_frame) }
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
  }
}
