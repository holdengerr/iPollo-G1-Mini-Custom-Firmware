/* Offline commissioning image. One fixed protective request, no mining grant.
 * Scalar arguments follow custom-pwmctl. A zero error mask is not feedback. */
#define _GNU_SOURCE
#ifndef OFFLINE_PWM_TEST
#define _FILE_OFFSET_BITS 64
#endif
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <errno.h>

#ifndef OFFLINE_PWM_TEST
#include "pwm_identity.h"
#endif
enum { OPEN_FAIL=1, PERIOD_FAIL=2, DUTY_FAIL=4, ENABLE_FAIL=8, CLOSE_FAIL=16 };
static unsigned apply(void) {
    unsigned mask=0;
    for (int i=0;i<4;i++) {
        char path[]="/dev/pwm1";
        path[8]+=(char)i;
#ifndef OFFLINE_PWM_TEST
        struct stat before;
        if (!route(path,(unsigned)i,&before)) {
            mask|=OPEN_FAIL<<(i*8);
            continue;
        }
#endif
        int fd=open(path,O_RDWR|O_CLOEXEC|O_NOFOLLOW);
        unsigned bad=0;
        if (fd<0) bad=OPEN_FAIL;
        else {
#ifndef OFFLINE_PWM_TEST
            struct stat st;
            if (fstat(fd,&st) || !same_node(&before,&st) ||
                !channel(&st,major(before.st_rdev),(unsigned)i)) bad=OPEN_FAIL;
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
#include "cooling_feedback.h"
static struct g1_tach tach;
static int state;
static bool paths_ok;
static uint64_t owner_birth;
static int publish(unsigned current,unsigned latched,uint64_t begin,uint64_t end) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) return -1;
    uint64_t now=(uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;
    bool post=paths_ok && state==GT_READY && after_request(&tach,current,begin,end,now);
    char data[512];
    int len=snprintf(data,sizeof data,
        "{\"pid\":%ld,\"owner_birth\":%llu,\"uptime_s\":%lld,\"attempt_s\":%lld,\"request_pct\":100,\"legacy_inhibited\":%s,"
        "\"begin_ms\":%llu,\"end_ms\":%llu,\"post_request\":%s,"
        "\"failure\":[%u,%u,%u,%u],\"latched_mask\":%u,\"tach_state\":%d,\"tach_pid\":%u,\"birth\":%llu,\"floor_ms\":%llu,\"display_rpm\":[%u,%u,%u,%u],\"mining_allowed\":false}\n",
        (long)getpid(),(unsigned long long)owner_birth,(long long)t.tv_sec,begin?(long long)(begin/1000):-1LL,paths_ok?"true":"false",
        (unsigned long long)begin,(unsigned long long)end,post?"true":"false",current&255,(current>>8)&255,
        (current>>16)&255,current>>24,latched,state,tach.pid,
        (unsigned long long)tach.birth,(unsigned long long)tach.floor,
        tach.rpm[0],tach.rpm[1],tach.rpm[2],tach.rpm[3]);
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

/* Read only the owner's fixed-size, root-owned publication. No service
 * startup, lock acquisition, helper execution, register or device access. */
static int status(void) {
    char data[512];
    struct stat st;
    ssize_t n=read_one(AT_FDCWD,"/tmp/g1-cooling.json",data,sizeof data,0,&st);
    uint64_t now=monotonic_ms();
    unsigned pid=0;
    unsigned long long stamp=0,birth=0;
    bool ok=n>2 && n==st.st_size && (st.st_mode&077)==0 && !memchr(data,0,n) &&
        data[n-2]=='}' && data[n-1]=='\n' &&
        sscanf(data,"{\"pid\":%u,\"owner_birth\":%llu,\"uptime_s\":%llu,",&pid,&birth,&stamp)==3 && birth &&
        pid>1 && now && stamp<=now/1000 && now/1000-stamp<3;
    if (ok) {
        uint64_t expected=birth;
        int root=open("/",O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        ok=root>=0 && cooling_generation(root,0,pid,&expected);
        if (root>=0 && close(root)) ok=false;
    }
    bool inhibited=ok && strstr(data,"\"legacy_inhibited\":true,");
    printf("{\"status\":\"%s\",\"controller_running\":null,"
           "\"commissioning\":true,\"mining_allowed\":false,"
           "\"rail_telemetry\":{\"ok\":false,\"error\":\"no rail telemetry provided\"},"
           "\"status_uptime_s\":%llu.%03llu,\"cooling\":%s}\n",
           inhibited?"legacy startup inhibited":"startup inhibition unverified",
           (unsigned long long)(now/1000),(unsigned long long)(now%1000),ok?data:"null");
    return 0;
}

int main(int argc,char **argv) {
    if (argc==2 && !strcmp(argv[1],"--status")) return status();
    if (argc!=1 || geteuid()!=0) return 2;
    const char *path="/var/run/g1-cooling.lock";
    int lock=open(path,O_RDWR|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
    bool fresh=lock>=0;
    if (!fresh && errno==EEXIST) lock=open(path,O_RDWR|O_NOFOLLOW|O_CLOEXEC);

    struct stat st;
    if (lock<0 || fstat(lock,&st) || !S_ISREG(st.st_mode) || st.st_uid ||
        (st.st_mode&077) || st.st_nlink!=1 || flock(lock,LOCK_EX|LOCK_NB)) return 1;
    unsigned latched=history(lock,fresh),current=0;
    unsigned saved=~latched;
    int root=open("/",O_DIRECTORY|O_CLOEXEC|O_RDONLY);
    if (root<0 || !cooling_generation(root,0,(uint32_t)getpid(),&owner_birth)) {
        owner_birth=0;
        latched|=HISTORY_ERROR;
    }
    uint64_t start=monotonic_ms();
    char uuid[40];
    int boot=open("/proc/sys/kernel/random/boot_id",O_RDONLY|O_CLOEXEC);
    if (boot>=0) {
        if (read(boot,uuid,sizeof uuid)==37 && uuid[36]=='\n') {
            tach.boot=1469598103934665603ULL;
            for (int i=0;i<36;i++) tach.boot=(tach.boot^(unsigned char)uuid[i])*1099511628211ULL;
        }
        close(boot);
    }
    uint64_t begin=0,end=0,due=0;
    for (;;) {
        uint64_t tick=monotonic_ms();
        if (!tick || !due || tick>=due || tick<end) {
            begin=tick;
            current=apply();
            end=monotonic_ms();
            latched|=current;
            if (!begin || end<begin) {
                latched|=HISTORY_ERROR;
                due=0;
            } else due=end+(current?2000:120000);
        }
        paths_ok=root>=0 && legacy_inhibited(root,0);
        if (!paths_ok) latched|=0x00800000u;
        uint64_t now=monotonic_ms();
        if (state!=GT_STOP) {
            bool priming=state==GT_PRIMING;
            bool late=!start || now<start || (priming && now-start>=12000);
            bool valid=!late && tach.boot && root>=0 && sample(root,0,&tach);
            if (valid && priming && tach.checked-start>=12000) late=true;
            if (late || !valid) {
                if (!priming || late || !tach.boot || root<0) {
                    state=GT_STOP;
                    latched|=TACH_LOSS;
                    due=0;
                }
                uint64_t boot_tag=tach.boot;
                tach=(struct g1_tach){.boot=boot_tag};
            } else if (tach.floor) {
                state=GT_READY;
            }
        }
        if (publish(current,latched,begin,end)) latched|=HISTORY_ERROR;
        if (saved!=latched) {
            if (save_history(lock,latched)) saved=latched;
            else latched|=HISTORY_ERROR;
        }
        struct timespec delay={0,250000000};
        while (nanosleep(&delay,&delay) && errno==EINTR) {}
    }
}
#endif
