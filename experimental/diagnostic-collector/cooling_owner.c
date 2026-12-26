/* Offline commissioning image. One fixed protective request, no mining grant.
 * Scalar arguments follow custom-pwmctl. A zero error mask is not feedback. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <errno.h>

enum { OPEN_FAIL=1, PERIOD_FAIL=2, DUTY_FAIL=4, ENABLE_FAIL=8, CLOSE_FAIL=16 };
static unsigned apply(void) {
    unsigned mask=0;
    for (int i=0;i<4;i++) {
        char path[]="/dev/pwm1";
        path[8]+=(char)i;
        int fd=open(path,O_RDWR|O_CLOEXEC|O_NOFOLLOW);
        unsigned bad=0;
        if (fd<0) bad=OPEN_FAIL;
        else {
#ifndef OFFLINE_PWM_TEST
            struct stat st;
            if (fstat(fd,&st) || !S_ISCHR(st.st_mode) || st.st_uid!=0) bad=OPEN_FAIL;
            else
#endif
            /* Never enable a channel after an incomplete configuration. */
            if (ioctl(fd,0x40044101UL,40000)!=0) bad=PERIOD_FAIL;
            else if (ioctl(fd,0x40044102UL,40000)!=0) bad=DUTY_FAIL;
            else if (ioctl(fd,0x40044103UL,1)!=0) bad=ENABLE_FAIL;
            if (close(fd)) bad|=CLOSE_FAIL;
        }
        mask|=bad<<(i*8);
    }
    return mask;
}

#ifdef OFFLINE_PWM_TEST
int main(void) {
    unsigned mask=apply();
    printf("mask=%08x\n",mask);
    return mask!=0;
}
#else
static int publish(unsigned current,unsigned latched,long long attempted) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) return -1;
    char data[320];
    int len=snprintf(data,sizeof data,
        "{\"pid\":%ld,\"uptime_s\":%lld,\"attempt_s\":%lld,\"request_pct\":100,"
        "\"failure\":[%u,%u,%u,%u],\"latched_mask\":%u,\"mining_allowed\":false}\n",
        (long)getpid(),(long long)t.tv_sec,attempted,current&255,(current>>8)&255,
        (current>>16)&255,current>>24,latched);
    if (len<1 || (size_t)len>=sizeof data) return -1;
    char tmp[]="/tmp/g1-cooling.XXXXXX";
    int fd=mkostemp(tmp,O_CLOEXEC);
    if (fd<0) return -1;
    int ok=write(fd,data,(size_t)len)==len;
    if (close(fd) || !ok || rename(tmp,"/tmp/g1-cooling.json")) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

int main(int argc,char **argv) {
    (void)argv;
    if (argc!=1 || geteuid()!=0) return 2;
    int lock=open("/var/run/g1-cooling.lock",O_RDWR|O_CREAT|O_NOFOLLOW|O_CLOEXEC,0600);
    struct stat st;
    if (lock<0 || fstat(lock,&st) || !S_ISREG(st.st_mode) || st.st_uid ||
        st.st_nlink!=1 || flock(lock,LOCK_EX|LOCK_NB)) return 1;
    unsigned latched=0,current=0,until=0;
    long long attempted=-1;
    for (;;) {
        if (!until) {
            struct timespec t;
            attempted=clock_gettime(CLOCK_MONOTONIC,&t)?-1:(long long)t.tv_sec;
            current=apply();
            latched|=current;
            until=current?2:120;
        }
        if (publish(current,latched,attempted)) latched|=0x80000000u;
        struct timespec delay={1,0};
        while (nanosleep(&delay,&delay) && errno==EINTR) {}
        until--;
    }
}
#endif
