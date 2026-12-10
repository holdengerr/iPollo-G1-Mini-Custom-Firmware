    .option norvc
    .option norelax
    .section .source.entry,"ax",@progbits
    .globl _start
_start:
    li t0, 0x47853d21
    bne t0, t3, loader_reject
    li t0, 0xbc127658
    bne t0, t4, loader_reject
    j boot_entry
loader_reject:
    csrci mstatus, 8
    csrw mie, zero
    li t0, 0x4f000208
    li t1, 0x674c1201
    sw t1, 0(t0)
1:  j 1b

    .section .text.source_async_enter,"ax",@progbits
    .globl source_async_enter
source_async_enter:
    csrci mstatus, 8
    la t0, async_fault
    csrw mtvec, t0
    csrw mie, zero
    j seam_layout_entry_c
async_fault:
    li t0, 0x4f000208
    li t1, 0x674c1203
    sw t1, 0(t0)
2:  j 2b
