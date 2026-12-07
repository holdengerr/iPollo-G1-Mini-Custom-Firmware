OUTPUT_ARCH(riscv)
ENTRY(e_init_entry)
PHDRS { code PT_LOAD FLAGS(5); ram PT_LOAD FLAGS(6); }
SECTIONS
{
    .seam.constants 0x4140 (NOLOAD) :
    {
        work_address_table = .;
        *(.rodata.addresses.*)
        work_address_table_end = .;
    } : ram
    .seam.session 0x4300 (NOLOAD) :
    {
        KEEP(*(.seam.session))
        async_session_end = .;
    } : ram
    intake_stack_bottom = 0x5000;
    intake_stack_top = 0x6dc0;
    .text 0x17e10 :
    {
        KEEP(*(.seam.entry))
        *(.text .text.*)
        KEEP(*(.seam.endpoint))
        . = ALIGN(4);
        work_code_end = .;
    } : code
    .unexpected : { *(.rodata* .srodata* .data* .sdata* .bss* .sbss* COMMON) }
    /DISCARD/ : { *(.comment .eh_frame* .note*) }
}
ASSERT(e_init_entry == 0x17e10, "wrong A4 hook destination")
ASSERT(d_runtime_endpoint + 12 == work_code_end, "endpoint not final")
ASSERT(SIZEOF(.seam.constants) <= 16, "initializer table exceeds reserved slot")
ASSERT(async_session_end <= intake_stack_bottom, "session/stack overlap")
ASSERT(intake_stack_top + 16 == 0x6dd0, "high guard overlap")
ASSERT(SIZEOF(.unexpected) == 0, "unexpected data footprint")
