/* Read-only observations through the same bridge and advisory lock as g1ctl.
 * No regulator mailbox access. Status low word is sensor1, UART reports sensor0.
 * A delay reload is evidence of scheduling, not an ADC accuracy guarantee. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <linux/magic.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int bus;
static uint32_t get(uint32_t address)
{
    unsigned char p[4] = {address >> 24, address >> 16, address >> 8, address};
    unsigned char d[4];
    if (write(bus,p,4) != 4 || read(bus,d,4) != 4) _exit(2);
    return (uint32_t)d[0]<<24 | (uint32_t)d[1]<<16 | (uint32_t)d[2]<<8 | d[3];
}

int main(int argc,char **argv)
{
    if (argc==4 && !strcmp(argv[1],"owned")) {
        struct stat s;
        if (lstat(argv[2],&s) || s.st_uid || s.st_gid) return 1;
        if (!strcmp(argv[3],"700"))
            return !S_ISDIR(s.st_mode) || (s.st_mode&07777)!=0700;
        return strcmp(argv[3],"400") || !S_ISREG(s.st_mode) ||
               s.st_nlink!=1 || (s.st_mode&07777)!=0400;
    }
    int held = argc == 2 && !strcmp(argv[1],"held");
    if (!held && (argc != 2 || strcmp(argv[1],"active"))) return 2;
    alarm(2);
    int lock = open("/tmp/g1m-mcu-i2c.lock",O_RDWR|O_NOFOLLOW);
    if (lock < 0 || flock(lock,LOCK_EX)) return 2;
    bus = open("/dev/i2c-0",O_RDWR);
    if (bus < 0 || ioctl(bus,0x0703,0x7e)) return 2;
    if (get(0x4f000200) != 0xffbefa6b) return 3;
    if (held && (get(0x40000100) != 0x10001 || get(0x40000118) != 0x10001 ||
                 get(0x6dd8) || get(0x6dec))) return 4;
    uint32_t ticks = get(0x3de4), left = get(0x6dd4), word = get(0x6fd0);
    uint32_t watchdog=get(0x6dd8), governor=get(0x6dec);
    if (get(0x4f000200) != 0xffbefa6b || (held && (watchdog || governor))) return 3;
    unsigned code = 0;
    for (int i=12; i>=0; i-=4) {
        unsigned digit = (word >> i) & 15;
        if (digit > 9) return 5;
        code = code*10 + digit;
    }
    printf("%u %u %u %u %u\n",ticks,left,code,watchdog,governor);
    return 0;
}
