    .section .loader.entry,"ax",@progbits
    .option norvc
    .option norelax
    .global _loader_start
_loader_start:
    csrci mstatus, 8
    la sp, loader_stack_top
    la t0, loader_fail
    csrw mtvec, t0
    jal ra, full_loader_main
loader_fail:
    li t0, 0x4f000208
    li t1, 0x4643ff10
    sw t1, 0(t0)
1:  j 1b
