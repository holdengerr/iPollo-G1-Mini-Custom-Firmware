/* Replace one foreground sleep only. Fixed addresses from the existing
 * installed-image reader. No observer runs between operator checks. */
#define main service_probe_main
#include "service_probe.c"
#undef main
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/prctl.h>

static int absent(const char *path)
{
    struct stat s;
    return lstat(path,&s)<0 && errno==ENOENT;
}
static int active(unsigned pid)
{
    char path[64],exe[128],extra;
    unsigned who=0;
    uint64_t stamp=0;
    snprintf(path,sizeof path,"/proc/%u/exe",pid);
    ssize_t n=readlink(path,exe,sizeof exe-1);
    if(n<=0) return 0;
    exe[n]=0;
#ifdef REPLACE_RUN
    if(strcmp(exe,"/tmp/g1-native-replace/g1-tuned")) return 0;
#else
    if(strcmp(exe,"/tmp/g1-native-phase/g1-tuned")) return 0;
#endif
    FILE *f=fopen("/var/run/g1-tuned/ready","re");
    if(!f) return 0;
    int fields=fscanf(f,"%u %"SCNu64" %c",&who,&stamp,&extra);
    int ok=fields==2 && !ferror(f) && who==pid;
    struct timespec t;
    if(fclose(f) || !ok || clock_gettime(CLOCK_BOOTTIME,&t)) return 0;
    return (uint64_t)t.tv_sec-stamp<=3 &&
           absent("/var/run/g1-tuned/release") && absent("/tmp/g1-power.busy");
}
static int until(uint64_t ms)
{
    struct timespec t={.tv_sec=ms/1000,.tv_nsec=(ms%1000)*1000000};
    return clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&t,NULL);
}
int main(int argc,char **argv)
{
    pid_t parent=getppid();
    if(argc!=2 || parent<=1 || prctl(PR_SET_PDEATHSIG,SIGKILL) ||
       getppid()!=parent || signal(SIGALRM,SIG_DFL)==SIG_ERR) return 1;
    alarm(2);
    char *end;
    unsigned long pid=strtoul(argv[1],&end,10);
    if(*end || pid<=1 || pid>4194304 || !active(pid)) return 2;
    int lock=open("/tmp/g1m-mcu-i2c.lock",O_RDWR|O_NOFOLLOW|O_CLOEXEC);
    if(lock<0) return 3;
    uint64_t start=monotonic_ms();
    for(unsigned i=0;i<10;i++){
        uint64_t slot=start+100*i;
        if(until(slot)) return 4;
        if(monotonic_ms()>slot+15) {
            printf("late %u %"PRIu64"\n",(unsigned)pid,slot);
            continue;
        }
        if(flock(lock,LOCK_EX|LOCK_NB)){
            if(errno!=EWOULDBLOCK) return 5;
            printf("busy %u %"PRIu64"\n",(unsigned)pid,slot);
            continue;
        }
        if(!active(pid)) return 6;
        bus=open("/dev/i2c-0",O_RDWR|O_CLOEXEC);
        if(bus<0 || ioctl(bus,0x0703,0x7e)) return 7;
        uint64_t a=monotonic_ms();
        if(a>slot+20 || get(0x4f000200)!=0xffbefa6b) return 8;
        uint32_t t=get(0x3de4),graphs=get(0x41000040),phase=get(0x41000030);
        uint32_t left=get(0x6dd8),u=get(0x3de4);
        if(get(0x4f000200)!=0xffbefa6b) return 9;
        uint64_t b=monotonic_ms();
        if(close(bus) || flock(lock,LOCK_UN) || b-a>20 || !active(pid)) return 10;
        printf("sample %u %"PRIu64" %"PRIu64" %u %u %u %u %u %"PRIu64"\n",
               (unsigned)pid,slot,a,t,graphs,phase,left,u,b);
        if(fflush(stdout)) return 11;
    }
    return fflush(stdout)!=0;
}
