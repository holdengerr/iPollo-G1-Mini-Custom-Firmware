#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define I2C_SLAVE 0x0703
#define MCU_SLAVE 0x7e
#define MCU_LOCK_PATH "/tmp/g1m-mcu-i2c.lock"

struct bus_context {
  int fd;
  int lock_fd;
  char path[32];
};

static int parse_u32(const char *text, uint32_t *value) {
  char *end = NULL;
  unsigned long parsed;

  if (!text || !*text) return 0;
  parsed = strtoul(text, &end, 0);
  if (!end || *end != '\0' || parsed > 0xffffffffUL) return 0;
  *value = (uint32_t)parsed;
  return 1;
}

static int read_full(int fd, unsigned char *buf, size_t len) {
  size_t done = 0;
  while (done < len) {
    ssize_t count = read(fd, buf + done, len - done);
    if (count < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    if (count == 0) return -1;
    done += (size_t)count;
  }
  return 0;
}

static int write_full(int fd, const unsigned char *buf, size_t len) {
  size_t done = 0;
  while (done < len) {
    ssize_t count = write(fd, buf + done, len - done);
    if (count < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    if (count == 0) return -1;
    done += (size_t)count;
  }
  return 0;
}

static void close_bus(struct bus_context *ctx) {
  if (ctx->fd >= 0) close(ctx->fd);
  if (ctx->lock_fd >= 0) {
    flock(ctx->lock_fd, LOCK_UN);
    close(ctx->lock_fd);
  }
  ctx->fd = -1;
  ctx->lock_fd = -1;
}

static int open_bus_locked(int bus, struct bus_context *ctx, char *err, size_t err_len) {
  ctx->fd = -1;
  ctx->lock_fd = open(MCU_LOCK_PATH, O_CREAT | O_RDWR, 0660);
  if (ctx->lock_fd < 0) {
    snprintf(err, err_len, "open lock %s: %s", MCU_LOCK_PATH, strerror(errno));
    return -1;
  }
  if (flock(ctx->lock_fd, LOCK_EX) < 0) {
    snprintf(err, err_len, "lock %s: %s", MCU_LOCK_PATH, strerror(errno));
    close_bus(ctx);
    return -1;
  }

  snprintf(ctx->path, sizeof(ctx->path), "/dev/i2c-%d", bus);
  ctx->fd = open(ctx->path, O_RDWR);
  if (ctx->fd < 0) {
    snprintf(err, err_len, "open %s: %s", ctx->path, strerror(errno));
    close_bus(ctx);
    return -1;
  }
  if (ioctl(ctx->fd, I2C_SLAVE, MCU_SLAVE) < 0) {
    snprintf(err, err_len, "ioctl I2C_SLAVE 0x%02x on %s: %s", MCU_SLAVE, ctx->path, strerror(errno));
    close_bus(ctx);
    return -1;
  }
  return 0;
}

static int read_reg(struct bus_context *ctx, uint32_t reg, uint32_t *value,
                    char *err, size_t err_len) {
  for (int attempt = 1; attempt <= 3; attempt++) {
    unsigned char addr[4] = {
      (unsigned char)(reg >> 24),
      (unsigned char)(reg >> 16),
      (unsigned char)(reg >> 8),
      (unsigned char)reg,
    };
    unsigned char data[4] = {0, 0, 0, 0};

    if (write_full(ctx->fd, addr, sizeof(addr)) == 0 &&
        read_full(ctx->fd, data, sizeof(data)) == 0) {
      *value = ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
               ((uint32_t)data[2] << 8) | (uint32_t)data[3];
      return 0;
    }
    snprintf(err, err_len, "attempt %d on %s reg=0x%08x failed: %s",
             attempt, ctx->path, reg, strerror(errno));
    usleep(50000);
  }
  return -1;
}

static int read_on_bus(int bus, const uint32_t *regs, uint32_t *values, size_t count,
                       char *err, size_t err_len) {
  struct bus_context ctx;

  if (open_bus_locked(bus, &ctx, err, err_len) < 0) return -1;
  for (size_t i = 0; i < count; i++) {
    if (read_reg(&ctx, regs[i], &values[i], err, err_len) < 0) {
      close_bus(&ctx);
      return -1;
    }
  }
  close_bus(&ctx);
  return 0;
}

static void usage(const char *name) {
  fprintf(stderr, "usage: %s [--bus N] <register>\n", name);
  fprintf(stderr, "       %s [--bus N] --pair <register-1> <register-2>\n", name);
}

int main(int argc, char **argv) {
  int bus_override = -1;
  int arg = 1;
  int pair = 0;
  uint32_t regs[2] = {0, 0};
  size_t count = 1;

  if (argc > arg + 1 && strcmp(argv[arg], "--bus") == 0) {
    bus_override = atoi(argv[arg + 1]);
    arg += 2;
  }
  if (argc > arg && strcmp(argv[arg], "--pair") == 0) {
    pair = 1;
    count = 2;
    arg++;
  }
  if ((!pair && argc - arg != 1) || (pair && argc - arg != 2)) {
    usage(argv[0]);
    return 2;
  }
  for (size_t i = 0; i < count; i++) {
    if (!parse_u32(argv[arg + (int)i], &regs[i])) {
      fprintf(stderr, "invalid register: %s\n", argv[arg + (int)i]);
      return 2;
    }
  }

  for (int bus = bus_override >= 0 ? bus_override : 0;
       bus <= (bus_override >= 0 ? bus_override : 2); bus++) {
    uint32_t values[2] = {0, 0};
    char err[192] = "";
    if (read_on_bus(bus, regs, values, count, err, sizeof(err)) == 0) {
      for (size_t i = 0; i < count; i++) {
        printf("bus=%d reg=0x%08x value=0x%08x\n", bus, regs[i], values[i]);
      }
      return 0;
    }
    fprintf(stderr, "bus=%d error=%s\n", bus, err);
  }
  return 1;
}
