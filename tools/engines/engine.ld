/* Engine image: one flat block at 0x01F00000 (free SDRAM in R246; op1r uses 0x01E00000-0x01E20000).
   .bss goes inside .data so objcopy -O binary emits it as zeros and the LDR block initialises it. */
ENTRY(__engine_start)
SECTIONS
{
    . = 0x01F00000;
    __engine_start = .;
    .text : { *(.text.hooks) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) *(.sdata*) *(.bss*) *(.sbss*) *(COMMON) }
    __engine_end = .;
    /* effects' delay lines: after the image, not stored in it (the effects clear them on reset) */
    .fxbuf (NOLOAD) : ALIGN(4) { *(.fxbuf*) }
    __memory_end = .;
    /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) }
}
