OUTPUT_ARCH(riscv)
ENTRY(_loader_start)
PHDRS { code PT_LOAD FLAGS(5); }
SECTIONS
{
    loader_stack_top = 0x6dc0;
    .text 0x1000 : { KEEP(*(.loader.entry)) *(.text .text.*) . = ALIGN(4); loader_code_end = .; } : code
    .unexpected : { *(.rodata* .srodata* .data* .sdata* .bss* .sbss* COMMON) }
    /DISCARD/ : { *(.comment .eh_frame* .note*) }
}
ASSERT(_loader_start == 0x1000, "wrong loader entry")
ASSERT(loader_code_end < 0x3000, "loader code overlaps app data")
ASSERT(SIZEOF(.unexpected) == 0, "unexpected loader data")
