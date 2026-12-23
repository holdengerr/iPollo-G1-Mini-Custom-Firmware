/* Compile as a single translation unit. All device operations are simulated. */
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <errno.h>

static int fault, calls, channels, closes, duty;
static int operation(void) {
  if (++calls != fault) return 0;
  errno = EIO;
  return -1;
}
static int fake_open(const char *path, int flags) {
  char expected[32];
  snprintf(expected, sizeof expected, "/dev/pwm%d", ++channels);
  assert(!strcmp(path, expected) && flags == O_RDWR);
  return operation() ? -1 : channels;
}
static int fake_ioctl(int fd, unsigned long request, int value) {
  assert(fd == channels);
  assert(request >= 0x40044101 && request <= 0x40044103);
  assert(value == (request == 0x40044103 ? 1 : request == 0x40044102 ? duty : 40000));
  return operation();
}
static int fake_close(int fd) {
  assert(fd == channels);
  ++closes;
  return operation();
}
#define open fake_open
#define ioctl fake_ioctl
#define close fake_close
#define main pwm_entry
#include "../src/miner/native/custom-pwmctl.c"
#undef main

int main(void) {
  char *args[] = {"custom-pwmctl", "100", NULL};
  duty = 20000;
  args[1] = "50";
  assert(pwm_entry(2, args) == 0 && calls == 20 && closes == 4);
  duty = 40000;
  args[1] = "100";
  for (fault = 0; fault <= 20; ++fault) {
    calls = channels = closes = 0;
    int status = pwm_entry(2, args);
    assert(status == (fault ? 1 : 0));
    assert(channels == 4);
    assert(closes == (fault % 5 == 1 ? 3 : 4));
    assert(calls == (fault % 5 == 1 ? 16 : 20));
  }
  return 0;
}
