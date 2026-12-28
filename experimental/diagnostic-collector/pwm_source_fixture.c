/* Link with pinned fan_high_check.c compiled using open/ioctl/close macros.
 * All I/O is in-memory. No /dev path is opened by this fixture. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int channel;
static const char *fail;

static int fails(const char *step) {
    char expected[32];
    snprintf(expected, sizeof expected, "%d:%s", channel, step);
    return fail && strcmp(fail, expected) == 0;
}

__attribute__((constructor)) static void init_fixture(void) { fail = getenv("G1_FAKE_FAIL"); }

int __wrap_open(const char *path, int flags, ...) {
    if (!path || strlen(path) != 9 || memcmp(path, "/dev/pwm", 8) ||
        path[8] < '1' || path[8] > '4' ||
        (flags & (O_RDWR | O_CLOEXEC)) != (O_RDWR | O_CLOEXEC)) abort();
    channel = path[8] - '0';
    printf("OPEN %d\n", channel);
    if (fails("open")) { errno = ENOENT; return -1; }
    return 100 + channel;
}

int g1_fake_ioctl(int fd, unsigned long request, ...) {
    if (fd != 100 + channel) abort();
    va_list ap; va_start(ap, request); int arg = va_arg(ap, int); va_end(ap);
    const char *step;
    int expected;
    switch (request) {
    case 0x40044101UL: step = "period"; expected = 40000; break;
    case 0x40044102UL: step = "duty"; expected = 40000; break;
    case 0x40044103UL: step = "enable"; expected = 1; break;
    default: abort();
    }
    if (arg != expected) abort();
    printf("IOCTL %d %s %d\n", channel, step, arg);
    if (fails(step)) { errno = EIO; return -1; }
    return 0;
}

int g1_fake_close(int fd) {
    if (fd != 100 + channel) abort();
    printf("CLOSE %d\n", channel);
    if (fails("close")) { errno = EIO; return -1; }
    return 0;
}
