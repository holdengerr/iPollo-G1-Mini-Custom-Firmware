#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int fake_fd = -1, log_fd = -1, writes = 0;
static uint32_t pointer_reg, scratch;
static int (*real_open)(const char *, int, ...);
static ssize_t (*real_write)(int, const void *, size_t);
static ssize_t (*real_read)(int, void *, size_t);
static int (*real_close)(int);
static void resolve(void) {
  if (!real_open) real_open = dlsym(RTLD_NEXT, "open");
  if (!real_write) real_write = dlsym(RTLD_NEXT, "write");
  if (!real_read) real_read = dlsym(RTLD_NEXT, "read");
  if (!real_close) real_close = dlsym(RTLD_NEXT, "close");
}
static uint32_t be32(const unsigned char *p) {
  return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}
int open(const char *path, int flags, ...) {
  mode_t mode=0; va_list ap; resolve();
  if (flags & O_CREAT) { va_start(ap, flags); mode=va_arg(ap, int); va_end(ap); }
  if (strncmp(path,"/dev/i2c-",9)==0) {
    const char *log=getenv("G1_FAKE_I2C_LOG");
    fake_fd=real_open("/dev/null",O_RDWR);
    if (log) log_fd=real_open(log,O_CREAT|O_WRONLY|O_TRUNC,0600);
    return fake_fd;
  }
  return real_open(path,flags,mode);
}
int ioctl(int fd, unsigned long request, ...) {
  va_list ap; void *arg; va_start(ap,request); arg=va_arg(ap,void *); va_end(ap);
  if (fd==fake_fd && request==0x0703) return 0;
  int (*real_ioctl)(int,unsigned long,...)=dlsym(RTLD_NEXT,"ioctl");
  return real_ioctl(fd,request,arg);
}
ssize_t write(int fd, const void *buf, size_t n) {
  resolve();
  if (fd!=fake_fd) return real_write(fd,buf,n);
  const unsigned char *p=buf;
  if (n==4) {pointer_reg=be32(p);return 4;}
  if (n!=8) {errno=EINVAL;return -1;}
  const char *limit=getenv("G1_FAKE_FAIL_AFTER_WRITES");
  if (limit && writes>=atoi(limit)) {errno=ETIMEDOUT;return -1;}
  writes++;
  if (be32(p)==0x4f000230U) scratch=be32(p+4);
  if (log_fd>=0 && real_write(log_fd,p,8)!=8) {errno=EIO;return -1;}
  return 8;
}
ssize_t read(int fd, void *buf, size_t n) {
  resolve();
  if (fd!=fake_fd) return real_read(fd,buf,n);
  if (n!=4) {errno=EINVAL;return -1;}
  uint32_t v=0;
  if (pointer_reg==0x4f000230U) v=scratch;
  else {
    const char *key=NULL;
    if(pointer_reg==0x4f000200U) key="G1_FAKE_APP_CODE_CRC";
    if(pointer_reg==0x4f000204U) key="G1_FAKE_APP_DATA_CRC";
    if(pointer_reg==0x4f000208U) key="G1_FAKE_LOADER_CODE_CRC";
    if(pointer_reg==0x4f00020cU) key="G1_FAKE_LOADER_DATA_CRC";
    if(key && getenv(key)) v=(uint32_t)strtoul(getenv(key),NULL,0);
  }
  unsigned char *p=buf; p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;
  return 4;
}
int close(int fd) {
  resolve();
  if(fd==fake_fd) fake_fd=-1;
  if(fd==log_fd) log_fd=-1;
  return real_close(fd);
}
int fsync(int fd) {
  static int renamed = 0;
  const char *from=getenv("G1_FAKE_RENAME_PARENT_FROM");
  const char *to=getenv("G1_FAKE_RENAME_PARENT_TO");
  if (!renamed && from && to) {
    renamed=1;
    if (rename(from,to)<0) {errno=EIO;return -1;}
  }
  static int swapped = 0;
  const char *app=getenv("G1_FAKE_SWAP_APP_PATH");
  const char *replacement=getenv("G1_FAKE_SWAP_REPLACEMENT");
  if (!swapped && app && replacement) {
    swapped=1;
    if (rename(replacement,app)<0) {errno=EIO;return -1;}
  }
  int (*real_fsync)(int)=dlsym(RTLD_NEXT,"fsync");
  return real_fsync(fd);
}
