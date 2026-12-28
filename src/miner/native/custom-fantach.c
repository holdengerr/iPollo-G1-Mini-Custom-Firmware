#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>

#define DEFAULT_OUTPUT "/tmp/custom-fan-rpm.txt"
#define SAMPLES DEFAULT_OUTPUT ".samples"

static const int gpios[4] = {17, 16, 21, 20};

struct samples {
  unsigned low, high, pairs, rising, falling;
  unsigned unopened, seek_failed, read_failed, malformed;
  char prev; /* ASCII 0 or 1. NUL breaks adjacency after a bad sample. */
};

static bool write_file(const char *path, const char *value) {
  int fd = open(path, O_WRONLY);
  if (fd < 0) return false;
  size_t len = strlen(value);
  ssize_t n = write(fd, value, len);
  return close(fd) == 0 && n == (ssize_t)len;
}

static unsigned setup_gpio(int gpio) {
  char path[64];
  char value[16];
  unsigned faults = 0;

  snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d", gpio);
  if (access(path, F_OK) != 0) {
    snprintf(value, sizeof(value), "%d", gpio);
    if (!write_file("/sys/class/gpio/export", value)) faults |= 1;
    usleep(100000);
  }

  snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/direction", gpio);
  if (!write_file(path, "in")) faults |= 2;
  return faults;
}

static int open_gpio_value(int gpio) {
  char path[64];

  snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/value", gpio);
  return open(path, O_RDONLY);
}

static int read_gpio_fd(int fd, struct samples *s) {
  char c = '0';
  if (fd < 0) {
    s->unopened++;
    s->prev = 0;
    return 0;
  }

  /* Keep the original seek, read and return value for the RPM path. */
  off_t offset = lseek(fd, 0, SEEK_SET);
  ssize_t n = read(fd, &c, 1);
  bool bad = n == 1 && c != '0' && c != '1';
  if (offset != 0 || n != 1 || bad) {
    s->seek_failed += offset != 0;
    s->read_failed += n != 1;
    s->malformed += bad;
    s->prev = 0;
  } else {
    s->low += c == '0';
    s->high += c == '1';
    s->pairs += s->prev != 0;
    s->rising += s->prev == '0' && c == '1';
    s->falling += s->prev == '1' && c == '0';
    s->prev = c;
  }
  return n == 1 && c == '1';
}

static int64_t boot_ms(void) {
  struct timespec ts;
  if (clock_gettime(CLOCK_BOOTTIME, &ts) != 0) return -1;
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void publish_samples(unsigned seq, int64_t start, int64_t end,
                            const unsigned setup[4], const struct samples pin[4]) {
  if (start < 0 || end <= start) return;
  char tmp[] = SAMPLES ".XXXXXX";
  int fd = mkstemp(tmp);
  if (fd < 0) return;
  FILE *f = fdopen(fd, "w");
  if (!f) {
    close(fd);
    unlink(tmp);
    return;
  }
  bool ok = fprintf(f, "1 %u %lld %lld\n", seq, (long long)(end / 1000),
                    (long long)(end - start)) > 0;
  for (int i = 0; ok && i < 4; ++i) {
    const struct samples *s = &pin[i];
    ok = fprintf(f, "%d %u %u %u %u %u %u %u %u %u %u\n",
                 gpios[i], setup[i], s->low, s->high, s->pairs, s->rising,
                 s->falling, s->unopened, s->seek_failed, s->read_failed,
                 s->malformed) > 0;
  }
  if (fclose(f) != 0 || !ok || rename(tmp, SAMPLES) != 0) unlink(tmp);
}

/* Only the source build installs the separate reporting entry point.
 * The vendor shell has no stat applet. Check the open descriptor here. */
static bool parse_row(const char **pos, unsigned *row, int fields) {
  const char *p = *pos;
  for (int i = 0; i < fields; ++i) {
    if (*p < '0' || *p > '9') return false;
    if (*p == '0' && p[1] >= '0' && p[1] <= '9') return false;
    uint64_t n = 0;
    do {
      n = n * 10 + (*p++ - '0');
      if (n > UINT32_MAX) return false;
    } while (*p >= '0' && *p <= '9');
    row[i] = (unsigned)n;
    if (*p++ != (i + 1 == fields ? '\n' : ' ')) return false;
  }
  *pos = p;
  return true;
}

static bool valid_pin(const unsigned *v, int gpio) {
  if (v[0] != (unsigned)gpio || v[1] > 7) return false;
  for (int j = 2; j < 11; ++j) if (v[j] > 1000) return false;
  unsigned valid = v[2] + v[3], pairs = v[4], up = v[5], down = v[6];
  if (valid > 1000 || pairs > valid || up + down > pairs ||
      up > v[3] || down > v[2]) return false;
  unsigned gaps = 1000 - valid;
  if (!gaps && v[2] && v[3] && !up && !down) return false;
  if (pairs + gaps + 1 < valid || up > down + gaps + 1 ||
      down > up + gaps + 1) return false;
  if (v[7]) return v[7] == 1000 && valid == 0 && v[1] >= 4 &&
                   v[8] + v[9] + v[10] == 0;
  return v[8] <= gaps && v[9] + v[10] <= gaps &&
         v[8] + v[9] + v[10] >= gaps;
}

static void report_samples(void) {
  char buf[513];
  struct stat st;
  int fd = open(SAMPLES, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    puts(errno == ENOENT ? "status=missing" :
         errno == ELOOP ? "status=invalid" : "status=unavailable");
    return;
  }
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != 0 ||
      (st.st_mode & 07777) != 0600 || st.st_nlink != 1 ||
      st.st_size <= 0 || st.st_size >= (off_t)sizeof(buf)) {
    close(fd);
    puts("status=invalid");
    return;
  }
  ssize_t n = read(fd, buf, sizeof(buf));
  close(fd);
  if (n != st.st_size) { puts("status=unavailable"); return; }
  buf[n] = '\0';
  const char *p = buf;
  unsigned h[4], rows[4][11];
  if (!parse_row(&p, h, 4) || h[0] != 1 || !h[1] || !h[3] || h[3] > 60000)
    goto invalid;
  for (int i = 0; i < 4; ++i)
    if (!parse_row(&p, rows[i], 11) || !valid_pin(rows[i], gpios[i])) goto invalid;
  int64_t now = boot_ms();
  if (now < 0) { puts("status=unavailable"); return; }
  int64_t age = now / 1000 - h[2];
  if (p != buf + n || age < 0) goto invalid;
  if (age > 5) { puts("status=stale"); return; }
  printf("status=fresh window=%u age_s=%u duration_ms=%u\n", h[1], (unsigned)age, h[3]);
  for (int i = 0; i < 4; ++i) {
    const unsigned *v = rows[i];
    printf("gpio=%u setup=%u low=%u high=%u pairs=%u rises=%u falls=%u "
           "unopened=%u seek_failed=%u read_failed=%u malformed=%u\n",
           v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10]);
  }
  return;
invalid:
  puts("status=invalid");
}

int main(int argc, char **argv) {
  const char *name = argc ? strrchr(argv[0], '/') : NULL;
  if (argc && !strcmp(name ? name + 1 : argv[0], "g1-fan-samples")) {
    report_samples();
    return 0;
  }
  const char *out_path = argc > 1 ? argv[1] : DEFAULT_OUTPUT;
  bool diagnostic = strcmp(out_path, DEFAULT_OUTPUT) == 0;
  char tmp_path[128];
  int prev[4] = {0, 0, 0, 0};
  int value_fd[4] = {-1, -1, -1, -1};
  struct samples pin[4] = {0};
  unsigned setup[4], seq = 0;

  int length = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", out_path);
  if (length < 0 || (size_t)length >= sizeof(tmp_path)) return 1;

  for (int i = 0; i < 4; i++) {
    setup[i] = setup_gpio(gpios[i]);
    value_fd[i] = open_gpio_value(gpios[i]);
    prev[i] = read_gpio_fd(value_fd[i], &pin[i]);
    if (!pin[i].prev) setup[i] |= 4;
  }

  while (1) {
    int rising[4] = {0, 0, 0, 0};
    for (int i = 0; i < 4; i++)
      pin[i] = (struct samples){.prev = pin[i].prev};
    int64_t start = diagnostic ? boot_ms() : -1;

    for (int sample = 0; sample < 1000; sample++) {
      for (int i = 0; i < 4; i++) {
        int v = read_gpio_fd(value_fd[i], &pin[i]);
        if (v && !prev[i]) rising[i]++;
        prev[i] = v;
      }
      usleep(1000);
    }

    int64_t end = diagnostic ? boot_ms() : -1;
    ++seq;
    FILE *f = fopen(tmp_path, "w");
    if (f) {
      int n = fprintf(f, "%ld %d %d %d %d %d %d %d %d\n",
                      (long)time(NULL),
                      rising[0] * 25, rising[1] * 25, rising[2] * 25, rising[3] * 25,
                      rising[0], rising[1], rising[2], rising[3]);
      if (fclose(f) == 0 && n > 0 && rename(tmp_path, out_path) == 0 && diagnostic)
        publish_samples(seq, start, end, setup, pin);
    }
  }
}
