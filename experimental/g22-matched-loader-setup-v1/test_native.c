/* Exercise load_mcu only with pinned local files and a stubbed descriptor. */
#include <sys/types.h>
#include <time.h>
int trace_nanosleep(const struct timespec *request, struct timespec *remaining);
#define main held_loader_unused_main
#define write trace_write
#define read trace_read
#define sleep trace_sleep
#define nanosleep trace_nanosleep
#include "host_under_test.c"
#undef read
#undef write
#undef sleep
#undef nanosleep
#undef main
#include <assert.h>

extern ssize_t read(int, void *, size_t);
static const int fixture_fd = -112;
static const uint32_t release_reg = 0x400000a0U;
static uint32_t pointer;
static unsigned int releases, sleeps;
static const char *scenario;
static struct fw_image app, loader;

static uint32_t big(const unsigned char *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

ssize_t trace_write(int fd, const void *data, size_t count) {
  const unsigned char *p = data;
  assert(fd == fixture_fd);
  assert(count == 4 || count == 8);
  pointer = big(p);
  if (count == 4) {
    printf("trace pointer %08x\n", pointer);
    return 4;
  }
  uint32_t v = big(p + 4);
  printf("trace write %08x %08x\n", pointer, v);
  if (pointer == release_reg && v == 0x1fffU) ++releases;
  errno = ENXIO; /* Same native compatibility classification seen on hardware. */
  return -1;
}

ssize_t trace_read(int fd, void *data, size_t count) {
  if (fd != fixture_fd) return read(fd, data, count);
  assert(count == 4);
  unsigned char *p = data;
  uint32_t value;
  if (pointer == 0x1058U && !strcmp(scenario, "read-error")) {
    puts("trace read-error 00001058");
    errno = ENXIO;
    return -1;
  }
  if (pointer == 0x1000U || pointer == 0x1018U || pointer == 0x1030U || pointer == 0x1058U ||
      pointer == 0x1078U || pointer == 0x1084U || pointer == 0x1094U) {
    const unsigned char *word = loader.data + pointer - 0x1000U;
    value = (uint32_t)word[3] << 24 | (uint32_t)word[2] << 16 | (uint32_t)word[1] << 8 | word[0];
    if ((pointer == 0x1058U && !strcmp(scenario, "mismatch")) ||
        (pointer == 0x1000U && !strcmp(scenario, "anchor-mismatch"))) value ^= 1U;
  } else {
    switch (pointer) {
    case 0x1f000U: value = 0xd6682b17U; break;
    case 0x4f000200U: value = app.code_crc; break;
    case 0x4f000204U: value = 0xdeadbeefU; break;
    case 0x4f000208U: value = 0x84de2b69U; break;
    case 0x4f00020cU: value = loader.data_crc; break;
    default: assert(0 && "unexpected I2C read");
    }
  }
  p[0] = value >> 24; p[1] = value >> 16; p[2] = value >> 8; p[3] = value;
  printf("trace read %08x %08x\n", pointer, value);
  return 4;
}

unsigned int trace_sleep(unsigned int seconds) {
  assert(seconds == 4);
  ++sleeps;
  printf("trace sleep %u\n", seconds);
  return 0;
}

int trace_nanosleep(const struct timespec *request, struct timespec *remaining) {
  (void)remaining;
  assert(request->tv_sec == 0 && request->tv_nsec == 1000000L);
  puts("trace retry-sleep 1ms");
  return 0;
}

int main(int argc, char **argv) {
  assert(argc == 6);
  scenario = argv[1];
  assert(prepare_image(&app, argv[2], argv[3], 1) == 0);
  assert(prepare_image(&loader, argv[4], argv[5], 0) == 0);
  stock_write_compat = 1;
  verbose = 0;
  struct mcu fixture = {.fd = fixture_fd, .bus = 0};
  assert(load_mcu(&fixture, &app, &loader) == -1);
  if (!strcmp(scenario, "normal")) {
    assert(releases == 1 && sleeps == 1 && !strncmp(last_failure, "crc-mismatch ", 13));
  } else {
    assert(releases == 0 && sleeps == 0);
    if (!strcmp(scenario, "anchor-mismatch"))
      assert(!strcmp(last_failure, "matched-setup-anchor reg=0x00001000"));
    else
      assert(!strncmp(last_failure, !strcmp(scenario, "mismatch") ?
                      "matched-setup-mismatch " : "matched-setup-read ", !strcmp(scenario, "mismatch") ? 23 : 19));
  }
  free(app.data);
  free(loader.data);
  return 0;
}
