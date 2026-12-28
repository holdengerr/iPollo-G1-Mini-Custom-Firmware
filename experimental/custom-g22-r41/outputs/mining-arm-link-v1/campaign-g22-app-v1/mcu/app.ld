OUTPUT_ARCH(riscv)
ENTRY(_start)
PHDRS { code PT_LOAD FLAGS(5); ram PT_LOAD FLAGS(6); }
SECTIONS
{
    .seam.session 0x4300 (NOLOAD) : { KEEP(*(.seam.session)) sense_start = .; KEEP(*(.seam.sense)) session_end = .; } : ram
    boot_stack_bottom = 0x5000;
    boot_stack_top = 0x6dc0;
    .text 0x10000 : {
        KEEP(*(.source.entry))
        KEEP(*(.boot.entry))
        *(.text .text.*)
        KEEP(*(.seam.endpoint))
        . = ALIGN(4);
        app_code_end = .;
    } : code
    .unexpected : { *(.rodata* .srodata* .data* .sdata* .bss* .sbss* COMMON) }
    /DISCARD/ : { *(.comment .eh_frame* .note*) }
}
ASSERT(sense_start == 0x4ce8 && g1_sense_ram == sense_start, "sense location")
ASSERT(session_end == 0x4d00 && boot_stack_bottom - session_end == 768, "reserve")
ASSERT(_start == 0x10000, "wrong source app entry")
ASSERT((async_no_retry & 3) == 0, "terminal vector alignment")
ASSERT(app_code_end < 0x1f000, "app code overlaps loader data")
ASSERT(d_runtime_endpoint + 12 == app_code_end, "endpoint not final")
ASSERT(session_end <= boot_stack_bottom, "session/stack overlap")
ASSERT(SIZEOF(.unexpected) == 0, "unexpected data or literal pool")
