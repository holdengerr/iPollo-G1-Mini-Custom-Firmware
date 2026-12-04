    .option norvc
    .option norelax
    .section .seam.endpoint,"ax",@progbits
    .balign 4
    .global d_runtime_endpoint
d_runtime_endpoint:
    li a0, 0x5b95fcd3
    ret
