#define TOKEN_LOW 0x47853d21
#define TOKEN_HIGH 0xbc127658
#define RESULT_ADDRESS 0x4f000208

    .option norvc
    .option norelax

#if defined(BUILD_LOADER)
    .section .entry,"ax",@progbits
    .globl _start
_start:
    csrci mstatus, 8
    csrw mie, zero
    la t0, loader_trap
    csrw mtvec, t0
    li sp, 0x1ff50
    jal ra, loader_prepare
    beqz a0, count_reject
    li t3, TOKEN_LOW
    li t4, TOKEN_HIGH
    li t0, 0x10000
    jr t0
count_reject:
    li t1, 0x674c1104
    j report_loader
loader_trap:
    li t1, 0x674c1103
report_loader:
    li t0, RESULT_ADDRESS
    sw t1, 0(t0)
loader_park:
    j loader_park
#else
    .section .entry,"ax",@progbits
    .globl _start
_start:
    li t0, TOKEN_LOW
    bne t0, t3, token_reject
    li t0, TOKEN_HIGH
    bne t0, t4, token_reject
    li t1, 0x674c1101
    j report_app
token_reject:
    li t1, 0x674c1102
report_app:
    li t0, RESULT_ADDRESS
    sw t1, 0(t0)
app_park:
    j app_park
#endif
