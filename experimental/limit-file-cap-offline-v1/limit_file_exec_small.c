/* Offline-only ARM EABI file-size cap adapter; no libc or loader dependency. */
#include <stdint.h>

#define NR_EXIT 1
#define NR_EXECVE 11
#define NR_SETRLIMIT 75
#define RLIMIT_FSIZE 1

struct linux_rlimit { uint32_t cur, max; };

static long syscall2(long nr, long a, long b) {
    register long r0 asm("r0") = a;
    register long r1 asm("r1") = b;
    register long r7 asm("r7") = nr;
    asm volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r7) : "memory");
    return r0;
}

static long syscall3(long nr, long a, long b, long c) {
    register long r0 asm("r0") = a;
    register long r1 asm("r1") = b;
    register long r2 asm("r2") = c;
    register long r7 asm("r7") = nr;
    asm volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}

static unsigned cap(const char *s) {
    if (!s || !*s || *s == '0') return 0;
    unsigned n = 0;
    while (*s) {
        if (*s < '0' || *s > '9') return 0;
        unsigned digit = (unsigned)(*s++ - '0');
        if (n > 131072U || (n == 131072U && digit > 0)) return 0;
        n = n * 10U + digit;
    }
    if (n == 4096U || n == 16384U || n == 65536U ||
        n == 1048576U || n == 1310720U) return n;
    return 0;
}

__attribute__((used, noinline)) static int run(int argc, char **argv, char **envp) {
    if (argc < 3 || !argv[2] || argv[2][0] != '/') return 2;
    unsigned bytes = cap(argv[1]);
    if (!bytes) return 2;
    struct linux_rlimit limit = {bytes, bytes};
    if (syscall2(NR_SETRLIMIT, RLIMIT_FSIZE, (long)&limit) < 0) return 125;
    if (syscall3(NR_EXECVE, (long)argv[2], (long)&argv[2], (long)envp) < 0)
        return 127;
    return 127;
}

__attribute__((naked, used)) void _start(void) {
    asm volatile(
        "ldr r0, [sp]\n"
        "add r1, sp, #4\n"
        "add r2, r1, r0, lsl #2\n"
        "add r2, r2, #4\n"
        "bl run\n"
        "mov r7, #1\n"
        "svc 0\n"
    );
}
