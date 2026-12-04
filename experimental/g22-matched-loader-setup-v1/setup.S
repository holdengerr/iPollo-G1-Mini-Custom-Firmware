    .option norvc
    .option norelax
    .section .entry,"ax",@progbits
    .globl _start
_start:
    j setup
    .org 0x14, 0
setup:
    li t0, 0x40000000
    .globl early_read
early_read:
    lw t1, 0x80(t0)
    andi t1, t1, -17
    sw t1, 0x80(t0)
    jal t6, delay

    li t1, 0x10001
    .globl clock_write
clock_write:
    sw t1, 0x10c(t0)
    li t1, 0x33000000
    sw t1, 0x110(t0)
    li t1, 0xc8
    sw t1, 0x114(t0)
    li t1, 0x10000
    sw t1, 0x10c(t0)
    jal t6, delay

    li t1, 0x64313
    .globl control_write
control_write:
    sw t1, 0x80(t0)
    jal t6, delay
    li t1, 0xa38ab
    sw t1, 0x14(t0)

    li t0, 0x4f000000
    li t1, 0xf00
    .globl controller_write
controller_write:
    sw t1, 0x0c(t0)
    li t1, 0x80007e
    .globl target_write
target_write:
    sw t1, 0x10(t0)
    sw zero, 0x14(t0)

    .globl witness_store
    li t1, 0x84de2b69
witness_store:
    sw t1, 0x208(t0)
    .globl park
park:
    j park

delay:
    li t2, 10000
    .globl delay_iteration
delay_iteration:
    addi t2, t2, -1
    .rept 7
    nop
    .endr
    bnez t2, delay_iteration
    jr t6
