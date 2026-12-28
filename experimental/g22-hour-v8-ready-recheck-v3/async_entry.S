    .section .seam.entry,"ax",@progbits
    .option norvc
    .option norelax
    .global e_init_entry
e_init_entry:
    /* Timer0 remains active while the reconstructed initializer waits. */
    la    sp, intake_stack_top
    li    t0, 0x4f000208
    li    t1, 0x4db5e101
    sw    t1, 0(t0)
    jal   ra, e_init_bringup
    li    t0, 0x4f000208
    li    t1, 0x4db5e102
    sw    t1, 0(t0)
    j     rx_layout_entry

    .global rx_layout_entry
rx_layout_entry:
    csrci mstatus, 8
    la    t0, rx_layout_park
    csrw  mtvec, t0
    lui   t0, 7
    lhu   t1, -0x224(t0)
    li    t2, 1
    bne   t1, t2, rx_layout_park
    lw    t1, -0x228(t0)
    bnez  t1, rx_layout_park
    lui   t0, 4
    lhu   t1, -0x1fe(t0)
    bnez  t1, rx_layout_park
    lw    t1, -0x1fc(t0)
    bnez  t1, rx_layout_park
    lw    t1, -0x1f8(t0)
    bnez  t1, rx_layout_park

    /* First candidate-owned memory writes occur after every guard. */
    csrw  mie, zero
    la    sp, intake_stack_top
    jal   ra, seam_layout_entry_c
    .global rx_layout_park
rx_layout_park:
    j     rx_layout_park
