/* Offline only. Replace the loader entry point and redirect every GPIO read.
 * gcc -O2 -Wl,--wrap=open,--wrap=read,--wrap=close scripts/test-gpio-hints.c -o /tmp/test-gpio-hints
 */
#define main unused_loader_main
#include "../src/miner/native/custom-mcu-loader.c"
#undef main
#include <assert.h>

static const char *sample;
static ssize_t length;
static int opens, reads, closes, fail_close;

int __wrap_open(const char *path, int flags, ...) {
  assert(!strcmp(path, "/sys/class/gpio/gpio96/value") && flags == O_RDONLY);
  ++opens;
  return sample ? 42 : -1;
}

ssize_t __wrap_read(int fd, void *dst, size_t size) {
  assert(fd == 42 && sample && size == 3);
  ++reads;
  if (length > 0) memcpy(dst, sample, (size_t)length);
  return length;
}

int __wrap_close(int fd) {
  assert(fd == 42);
  ++closes;
  return fail_close ? -1 : 0;
}

int main(void) {
  static const struct { const char *data; ssize_t n; int expected; } cases[] = {
    {NULL, 0, -1}, {"", -1, -1}, {"", 0, -1}, {"0", 1, -1},
    {"0\n", 2, 0}, {"1\n", 2, 1}, {"2\n", 2, -1}, {"x\n", 2, -1},
    {"1\0", 2, -1}, {"0\nx", 3, -1}
  };
  for (size_t i = 0; i < sizeof(cases)/sizeof(cases[0]); ++i) {
    sample = cases[i].data;
    length = cases[i].n;
    assert(read_gpio_value(96) == cases[i].expected);
  }
  sample = "1\n";
  length = 2;
  fail_close = 1;
  assert(read_gpio_value(96) == -1);
  assert(opens == 11 && reads == 10 && closes == 10);
  puts("GPIO hint checks passed");
}
