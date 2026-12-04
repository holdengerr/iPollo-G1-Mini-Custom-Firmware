    .option norvc
    .option norelax
    .section .entry,"ax",@progbits
    .globl _start
_start:
    j publish
    .org 0x14, 0
publish:
    li t0, 0x4f000208
    li t1, 0x7394e265
    sw t1, 0(t0)
park:
    j park

    /* Keep the V4 loader code span and native packet count. */
    .org 0x230, 0
