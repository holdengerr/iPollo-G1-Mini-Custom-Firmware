/* Bounded diagnostic only. Never exports pins or controls the fans. */
#define _POSIX_C_SOURCE 200809L
#include "../campaign-tach-diagnostic-v1/tach.h"
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#ifdef LOCAL_FILES
#define BASE "./gpio"
#else
#define BASE "/sys/class/gpio/gpio"
#endif
static const int pin[]={17,16,21,20};
static uint64_t stamp(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t) || t.tv_sec<0) return 0;
    return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
int main(void) {
    struct tach_window w[4]={0};
    uint64_t first[4]={0},last[4]={0},prior[4]={0},gap[4]={0};
    int fd[4],bad=0;
    for (int i=0;i<4;i++) {
        char path[80];
        snprintf(path,sizeof path,BASE "%d/value",pin[i]);
        fd[i]=open(path,O_RDONLY|O_CLOEXEC|O_NONBLOCK);
    }
    uint64_t start=stamp();
    if (!start) return 2;
    for (int j=0;j<TACH_SLOTS;j++) {
        if (j && nanosleep(&(struct timespec){0,1000000},NULL)) return 2;
        for (int i=0;i<4;i++) {
            uint64_t before=stamp();
            if (before<start || before<last[i] || before-start>2000000000) return 2;
            char c=0;
            off_t off=fd[i]<0?-1:lseek(fd[i],0,SEEK_SET);
            int n=fd[i]<0?-1:(int)read(fd[i],&c,1);
            uint64_t after=stamp();
            if (after<before || after-start>2000000000) return 2;
            if (!j) first[i]=before;
            else if (after-prior[i]>gap[i]) gap[i]=after-prior[i];
            prior[i]=before;
            last[i]=after;
            w[i]=tach_sample(w[i],fd[i],off,n,c);
        }
    }
    puts("gpio,start_ns,end_ns,max_pair_span_ns,rising,falling,low,high,open_errors,seek_errors,read_errors,malformed,observed_mHz");
    for (int i=0;i<4;i++) {
        struct tach_window v=w[i];
        uint64_t span=last[i]-first[i];
        printf("%d,%"PRIu64",%"PRIu64",%"PRIu64",%u,%u,%u,%u,%u,%u,%u,%u,",
            pin[i],first[i],last[i],gap[i],v.rising,v.falling,v.low,v.high,
            v.unopened,v.seek_failed,v.read_failed,v.malformed);
        if (!tach_complete(v) || !span) { puts("NA"); bad=1; }
        else printf("%"PRIu64"\n",v.rising*UINT64_C(1000000000000)/span);
        if (fd[i]>=0 && close(fd[i])) bad=1;
    }
    return bad || fflush(stdout) || ferror(stdout);
}
