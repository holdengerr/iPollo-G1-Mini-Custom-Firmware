/* Minimal QEMU user-mode test glue. Never link into the miner. */
#include "link.h"

_Static_assert(sizeof(struct gl_mcu) == 1164, "MCU state drift");
_Static_assert(sizeof(struct gl_stream) == 284, "stream state drift");

void *memcpy(void *dst, const void *src, size_t n)
{
    for (size_t i = 0; i < n; ++i) ((unsigned char *)dst)[i] = ((const unsigned char *)src)[i];
    return dst;
}
void *memset(void *dst, int val, size_t n)
{
    for (size_t i = 0; i < n; ++i) ((unsigned char *)dst)[i] = (unsigned char)val;
    return dst;
}
int memcmp(const void *a, const void *b, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        int d = (int)((const unsigned char *)a)[i] - ((const unsigned char *)b)[i];
        if (d) return d;
    }
    return 0;
}
_Noreturn void gl_exit(int code)
{
    register int status __asm__("a0") = code;
    register int syscall __asm__("a7") = 93;
    __asm__ volatile("ecall" : : "r"(status), "r"(syscall) : "memory");
    __builtin_unreachable();
}

int main(void);
void _start(void) { gl_exit(main()); }
