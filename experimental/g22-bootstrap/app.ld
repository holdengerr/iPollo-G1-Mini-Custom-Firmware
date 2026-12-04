OUTPUT_ARCH(riscv)
ENTRY(_start)
PHDRS { code PT_LOAD FLAGS(5); ram PT_LOAD FLAGS(6); }
SECTIONS
{
    .seam.session 0x3f50 (NOLOAD) : { KEEP(*(.seam.session)) session_end = .; } : ram
    boot_stack_bottom = 0x4160;
    boot_stack_top = 0x6dc0;
    .text 0x10000 : {
        KEEP(*(.boot.entry))
        *(.text .text.*)
        KEEP(*(.seam.endpoint))
        . = ALIGN(4);
        app_code_end = .;
    } : code
    .unexpected : { *(.rodata* .srodata* .data* .sdata* .bss* .sbss* COMMON) }
    /DISCARD/ : { *(.comment .eh_frame* .note*) }
}
ASSERT(_start == 0x10000, "wrong app entry")
ASSERT(app_code_end < 0x1f000, "app code overlaps loader data")
ASSERT(session_end <= boot_stack_bottom, "session/stack overlap")
ASSERT(SIZEOF(.unexpected) == 0, "code-region data or uninitialized section")
