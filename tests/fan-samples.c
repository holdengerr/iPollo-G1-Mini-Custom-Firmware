/* Compile the real loop with synthetic GPIO, time and directory-local output. */
#include <assert.h>
#include <fcntl.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static jmp_buf done;
static unsigned slot[4], sleeps, exports, writes, opens, reads, windows;
static int seek_pin = -1;
static const int order[] = {17, 16, 21, 20};

static int fake_access(const char *path, int mode) {
  assert(mode == F_OK);
  return strcmp(path, "/sys/class/gpio/gpio17") == 0 ? -1 : 0;
}

static int fake_open(const char *path, int flags) {
  char expected[64];
  if (!strcmp(path, "/sys/class/gpio/export")) {
    assert(flags == O_WRONLY && !exports++);
    return -1;
  }
  assert(opens < 4);
  snprintf(expected, sizeof expected, "/sys/class/gpio/gpio%d/%s", order[opens],
           flags == O_RDONLY ? "value" : "direction");
  assert(!strcmp(path, expected));
  if (flags == O_WRONLY) return 20 + opens;
  assert(flags == O_RDONLY);
  return opens++ == 0 ? -1 : (int)opens - 1;
}

static ssize_t fake_write(int fd, const char *s, size_t n) {
  assert(fd == (int)writes++ + 20 && n == 2 && !memcmp(s, "in", 2));
  return fd == 20 ? 1 : 2;
}

static int fake_close(int fd) {
  assert(fd >= 20 && fd <= 23);
  return 0;
}

static off_t fake_seek(int fd, off_t off, int whence) {
  assert(seek_pin == -1 && !off && whence == SEEK_SET);
  assert(fd == 1 + (int)(reads % 3));
  if (sleeps == 2000) longjmp(done, 1);
  seek_pin = fd;
  return fd == 3 && (slot[3] == 1001 || slot[3] == 1003) ? -1 : 0;
}

static ssize_t fake_read(int fd, char *c, size_t n) {
  assert(seek_pin == fd && n == 1);
  seek_pin = -1;
  reads++;
  unsigned i = slot[fd]++;
  if (fd == 1 && i == 555) return -1;
  if (fd == 3 && i == 1003) return 0;
  if (fd == 1) *c = i <= 1000 ? '1' : '0';
  if (fd == 2) *c = i <= 1000 && i % 2 ? '1' : '0';
  if (fd == 3) *c = i == 1002 ? 'X' : (!i || (i >= 1001 && i <= 1007) ? '1' : '0');
  return 1;
}

static int fake_sleep(useconds_t us) {
  if (us == 100000) {
    assert(exports == 1 && !reads);
  } else {
    assert(us == 1000 && reads == 3 * (2 + sleeps));
    sleeps++;
  }
  return 0;
}

static time_t fake_time(time_t *t) {
  assert(!t);
  return 100 + sleeps / 1000;
}

static int fake_clock(clockid_t id, struct timespec *t) {
  assert(id == CLOCK_BOOTTIME);
  t->tv_sec = 100 + sleeps / 1000;
  t->tv_nsec = 0;
  return 0;
}

static const char *local_name(const char *p) {
  assert(!strncmp(p, "/tmp/", 5) && !strchr(p + 5, '/'));
  return p + 5;
}

static int fake_temp(char *p) {
  local_name(p);
  return mkstemp(p + 5);
}

static FILE *fake_output(const char *p, const char *mode) {
  return fopen(local_name(p), mode);
}

static int fake_unlink(const char *p) {
  return unlink(local_name(p));
}

static int fake_rename(const char *from, const char *to) {
  const char *dest = local_name(to);
  int side = strstr(dest, ".samples") != NULL;
  if (side && windows == 2 && getenv("FAIL_SECOND")) return -1;
  int rc = rename(local_name(from), dest);
  assert(!rc);
  if (!side) ++windows;
  char copy[64];
  snprintf(copy, sizeof copy, "%s%u", side ? "sample" : "rpm", windows);
  assert(link(dest, copy) == 0);
  return 0;
}

#define access fake_access
#define open fake_open
#define write fake_write
#define close fake_close
#define lseek fake_seek
#define read fake_read
#define usleep fake_sleep
#define time fake_time
#define clock_gettime fake_clock
#define mkstemp fake_temp
#define fopen fake_output
#define unlink fake_unlink
#define rename fake_rename
#define main helper_main
#ifndef HELPER
#define HELPER "../src/miner/native/custom-fantach.c"
#endif
#include HELPER
#undef main

int main(void) {
  char *args[] = {"custom-fantach", NULL};
  if (!setjmp(done)) helper_main(1, args);
  assert(exports == 1 && writes == 4 && opens == 4 && reads == 6003);
  assert(sleeps == 2000 && windows == 2);
  return 0;
}
