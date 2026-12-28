#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define I2C_SLAVE 0x0703
#define MCU_SLAVE 0x7e
#define MCU_LOCK_PATH "/tmp/g1m-mcu-i2c.lock"

static int write_full(int fd, const unsigned char *buf, size_t len) {
  size_t done = 0;
  while (done < len) {
    ssize_t n = write(fd, buf + done, len - done);
    if (n < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    if (n == 0) return -1;
    done += (size_t)n;
  }
  return 0;
}

static int read_full(int fd, unsigned char *buf, size_t len) {
  size_t done = 0;
  while (done < len) {
    ssize_t n = read(fd, buf + done, len - done);
    if (n < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    if (n == 0) return -1;
    done += (size_t)n;
  }
  return 0;
}

static int read_reg(int fd, uint32_t reg, uint32_t *value) {
  unsigned char addr[4] = {
    (unsigned char)(reg >> 24),
    (unsigned char)(reg >> 16),
    (unsigned char)(reg >> 8),
    (unsigned char)reg,
  };
  unsigned char data[4];

  if (write_full(fd, addr, sizeof(addr)) < 0 || read_full(fd, data, sizeof(data)) < 0) return -1;
  *value = ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
           ((uint32_t)data[2] << 8) | (uint32_t)data[3];
  return 0;
}

static int write_reg(int fd, uint32_t reg, uint32_t value) {
  unsigned char data[8] = {
    (unsigned char)(reg >> 24),
    (unsigned char)(reg >> 16),
    (unsigned char)(reg >> 8),
    (unsigned char)reg,
    (unsigned char)(value >> 24),
    (unsigned char)(value >> 16),
    (unsigned char)(value >> 8),
    (unsigned char)value,
  };
  ssize_t n = write(fd, data, sizeof(data));
  return (n == (ssize_t)sizeof(data) || errno == ENXIO) ? 0 : -1;
}

static void msleep(unsigned int ms) {
  usleep(ms * 1000U);
}

static int sane_mv(int value) {
  return value > 0 && value < 5000;
}

static int sane_current_raw(int value) {
  return value >= 0 && value < 5000;
}

static int sane_power_w(int value) {
  return value >= 0 && value < 1000;
}

static int read_word(int fd, int lock_fd, uint8_t dev, uint8_t reg, int *value) {
  uint32_t data = 0;
  uint32_t command = ((uint32_t)dev << 24) | (1U << 16) | ((uint32_t)reg << 8) | 2U;
  int word;
  int result = -1;

  if (value) *value = -1;
  if (flock(lock_fd, LOCK_EX) < 0) return -1;
  if (write_reg(fd, 0x4f000260U, 0) < 0 ||
      write_reg(fd, 0x4f000264U, 0) < 0 ||
      write_reg(fd, 0x4f000268U, command) < 0) goto done;
  msleep(250);
  if (read_reg(fd, 0x4f000260U, &data) < 0) goto done;

  word = (int)(((data >> 24) & 0xffU) | ((data >> 8) & 0xff00U));
  if (word == 0 || word == 0xffff) goto done;
  if (value) *value = word;
  result = 0;

done:
  flock(lock_fd, LOCK_UN);
  return result;
}

static void write_json(const char *output, int ok, int core_v, int ddr_v, int current,
                       int power, int vin, int pin, const char *core_dev, const char *ddr_dev) {
  char temp[160];
  FILE *file;
  /* dev describes VOUT only. These labels identify the requests, without
   * attesting to the active page, conversion freshness or calibration. */
  const char *core_source = core_v < 0 ? "missing" :
      core_dev && !strcmp(core_dev, "0x60-active-mini") ? "vout_command_x2" : "read_vout";

  snprintf(temp, sizeof(temp), "%s.tmp", output);
  file = fopen(temp, "w");
  if (!file) return;
  fprintf(file, "{\"updated_epoch\":%ld,\"ok\":%s,\"source\":\"mcu-bridge-pmbus\",",
          (long)time(NULL), ok ? "true" : "false");
  if (!ok) fprintf(file, "\"error\":\"no_pmbus_values\",");
  fprintf(file,
          "\"rails\":{\"ddr\":{\"dev\":\"%s\",\"vout_mv\":%d,\"iout_raw\":-1,"
          "\"iout_a\":-1.0,\"pout_w\":-1,\"vout_source\":\"%s\"},",
          ddr_dev ? ddr_dev : "profile", ddr_v, ddr_v < 0 ? "missing" : "vout_command_x2");
  fprintf(file,
          "\"core\":{\"dev\":\"%s\",\"vout_mv\":%d,\"iout_raw\":%d,"
          "\"iout_a\":%.1f,\"pout_w\":%d,\"vin_mv\":%d,\"pin_w\":%d,"
          "\"vout_source\":\"%s\",\"vin_source\":\"%s\",\"iout_source\":\"%s\","
          "\"pout_source\":\"%s\",\"pin_source\":\"%s\"}}}\n",
          core_dev ? core_dev : "0xc0-active-page", core_v, current,
          current >= 0 ? current / 10.0 : -1.0, power, vin, pin,
          core_source, vin < 0 ? "missing" : "read_vin",
          current < 0 ? "missing" : "0xc0-active-page/0x8c",
          power < 0 ? "missing" : "0xc0-active-page/0x96",
          pin < 0 ? "missing" : "0xc0-global/0x97");
  fclose(file);
  rename(temp, output);
}

static void collect_sample(const char *output) {
  int lock_fd = -1;
  int fd = -1;
  int core_v = -1, ddr_v = -1, current = -1, power = -1, vin = -1, pin = -1;
  int ok = 0;
  const char *core_dev = "0xc0-active-page";
  const char *ddr_dev = "profile";

  lock_fd = open(MCU_LOCK_PATH, O_CREAT | O_RDWR, 0660);
  if (lock_fd >= 0) {
    fd = open("/dev/i2c-0", O_RDWR);
    if (fd >= 0 && ioctl(fd, I2C_SLAVE, MCU_SLAVE) == 0) {
      int raw = -1;
      read_word(fd, lock_fd, 0xc0, 0x8b, &core_v);
      read_word(fd, lock_fd, 0xc0, 0x8c, &current);
      read_word(fd, lock_fd, 0xc0, 0x96, &power);
      read_word(fd, lock_fd, 0xc0, 0x88, &vin);
      read_word(fd, lock_fd, 0xc0, 0x97, &pin);

      if (!sane_mv(core_v) && read_word(fd, lock_fd, 0x60, 0x21, &raw) == 0 && raw > 0 && raw < 2500) {
        core_v = raw * 2;
        core_dev = "0x60-active-mini";
      }
      raw = -1;
      if (read_word(fd, lock_fd, 0x62, 0x21, &raw) == 0 && raw > 0 && raw < 2500) {
        ddr_v = raw * 2;
        ddr_dev = "0x62-active-mini";
      }

      if (!sane_mv(core_v)) core_v = -1;
      if (!sane_mv(ddr_v)) ddr_v = -1;
      if (!sane_current_raw(current)) current = -1;
      if (!sane_power_w(power)) power = -1;
      if (!sane_mv(vin)) vin = -1;
      if (!sane_power_w(pin)) pin = -1;
      ok = core_v >= 0 || ddr_v >= 0 || current >= 0 || power >= 0 || vin >= 0 || pin >= 0;
    }
  }

  if (fd >= 0) close(fd);
  if (lock_fd >= 0) {
    close(lock_fd);
  }
  write_json(output, ok, core_v, ddr_v, current, power, vin, pin, core_dev, ddr_dev);
}

int main(int argc, char **argv) {
  const char *output = "/tmp/g1-rail-telemetry.json";
  int interval = 30;
  int once = 0;

  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--once") == 0) {
      once = 1;
    } else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) {
      output = argv[++i];
    } else if (strcmp(argv[i], "--interval") == 0 && i + 1 < argc) {
      interval = atoi(argv[++i]);
    }
  }
  if (interval < 10) interval = 10;

  do {
    collect_sample(output);
    if (!once) sleep((unsigned int)interval);
  } while (!once);
  return 0;
}
