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
#include <time.h>
#include <inttypes.h>

static int bus;
static uint32_t get(uint32_t address)
{
    unsigned char p[4] = {address >> 24, address >> 16, address >> 8, address};
    unsigned char d[4];
    if (write(bus,p,4) != 4 || read(bus,d,4) != 4) _exit(2);
    return (uint32_t)d[0]<<24 | (uint32_t)d[1]<<16 | (uint32_t)d[2]<<8 | d[3];
}

static uint64_t monotonic_ms(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t) < 0) _exit(2);
    return (uint64_t)t.tv_sec*1000 + (uint64_t)t.tv_nsec/1000000;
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
    /* Sequential, not a snapshot. Retain complete words, including 44:
     * the two-byte result field does not establish the register width.
     * Neither a flat progress sample nor a window value diagnoses a stall. */
    uint64_t before=0, after=0;
    uint32_t first=0, graphs=0, window=0, progress=0, last=0;
#ifdef RECOVERY_RUN
    uint32_t total=0, recent=0, confirm=0;
#endif
    if (!held) {
        before=monotonic_ms();
        first=get(0x3de4);
        graphs=get(0x41000040);
        window=get(0x41000044);
        progress=get(0x41000030);
#ifdef RECOVERY_RUN
        /* Stock RAM only. Preserve the entire recent word. A change
         * across the two reads makes the intervening row ambiguous. */
        total=get(0x6de0);
        recent=get(0x6df0);
        confirm=get(0x6de0);
#endif
        last=get(0x3de4);
        after=monotonic_ms();
    }
    if (get(0x4f000200) != 0xffbefa6b || (held && (watchdog || governor))) return 3;
#ifdef RECOVERY_RUN
    if (!held && (after<before || after-before>20)) return 4;
#endif
    unsigned code = 0;
    for (int i=12; i>=0; i-=4) {
        unsigned digit = (word >> i) & 15;
        if (digit > 9) return 5;
        code = code*10 + digit;
    }
    printf("%u %u %u %u %u",ticks,left,code,watchdog,governor);
    if (!held)
        printf(" %" PRIu64 " %u %u %u %u %u %" PRIu64,
               before,first,graphs,window,progress,last,after);
#ifdef RECOVERY_RUN
    if (!held) printf(" %u %u %u",total,recent,confirm);
#endif
    putchar('\n');
    return 0;
}
