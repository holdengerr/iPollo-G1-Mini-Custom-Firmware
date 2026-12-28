OUTPUT_ARCH(riscv)
ENTRY(g1_sample_sensor0_bcd)
PHDRS { code PT_LOAD FLAGS(5); }
SECTIONS
{
    .text 0x1983c : { *(.text .text.*) . = ALIGN(4); } : code
    .unexpected : { *(.rodata* .srodata* .data* .sdata* .bss* .sbss* .got* COMMON) }
    /DISCARD/ : { *(.comment .eh_frame* .note*) }
}
ASSERT(ADDR(.text) == 0x1983c, "hour-v8 app boundary differs")
ASSERT(ADDR(.text) + SIZEOF(.text) <= 0x1f000, "callback code crosses loader data")
ASSERT(SIZEOF(.unexpected) == 0, "unexpected callback data or literal pool")
