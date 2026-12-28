OUTPUT_ARCH(riscv)
ENTRY(_start)
PHDRS { code PT_LOAD FLAGS(5); }
SECTIONS
{
    .text IMAGE_ENTRY : { KEEP(*(.entry)) *(.text .text.*) . = ALIGN(4); } : code
    .unexpected : { *(.rodata* .srodata* .data* .sdata* .bss* .sbss* COMMON) }
    /DISCARD/ : { *(.comment .eh_frame* .note*) }
}
ASSERT(_start == IMAGE_ENTRY, "unexpected entry address")
ASSERT(SIZEOF(.unexpected) == 0, "unexpected linked data")
