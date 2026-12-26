/* Opt-in diagnostic collector candidate. Install only after exclusive
 * UART routing, previous reader retirement and cache retirement are verified.
 * Never invoke any service, fallback monitor, bus command or UART write. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <linux/serial.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

enum { CAP=262144, PERIOD=1000 };
static const char device[]="/dev/ttyS2";
static const char directory[]="/tmp";
static const char output[]="ttyS2-debug-raw.bin";
static unsigned char ring[CAP];
static size_t used, head;
static volatile sig_atomic_t done;
static void stop(int sig) { (void)sig; done=1; }

static int64_t ms(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) return -1;
    return (int64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}
static void append(const unsigned char *buf,size_t n) {
    size_t first=n<CAP-head?n:CAP-head;
    memcpy(ring+head,buf,first);
    memcpy(ring,buf+first,n-first);
    head=(head+n)%CAP;
    used=used+n<CAP?used+n:CAP;
}
static bool dump(int fd,const unsigned char *buf,size_t n) {
    while (n) {
        ssize_t r=write(fd,buf,n);
        if (r<0 && errno==EINTR) continue;
        if (r<=0) return false;
        buf+=r;
        n-=(size_t)r;
    }
    return true;
}
static bool vacant(int dir) {
    struct stat st;
    return fstatat(dir,output,&st,AT_SYMLINK_NOFOLLOW)<0 && errno==ENOENT;
}
static bool matched(int dir,const struct stat *old) {
    struct stat st;
    return !fstatat(dir,output,&st,AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode) &&
        st.st_nlink==1 && st.st_dev==old->st_dev && st.st_ino==old->st_ino &&
        st.st_size==old->st_size && st.st_uid==geteuid();
}
static bool publish(int dir,struct stat *prior,bool first) {
    char tmp[80];
    snprintf(tmp,sizeof tmp,".g1-debug-%ld.new",(long)getpid());
    int fd=openat(dir,tmp,O_WRONLY|O_CLOEXEC|O_NOFOLLOW|O_EXCL|O_CREAT,0600);
    if (fd<0) return false;
    struct stat st;
    size_t begin=used==CAP?head:0;
    bool ok=dump(fd,ring+begin,used-begin) && dump(fd,ring,begin) && !fstat(fd,&st);
    if (close(fd)) ok=false;
    if (ok && first) {
        ok=!linkat(dir,tmp,dir,output,0);
        if (unlinkat(dir,tmp,0)) return false;
    } else if (!ok || !matched(dir,prior) || renameat(dir,tmp,dir,output)) {
        (void)unlinkat(dir,tmp,0);
        return false;
    }
    if (!ok || !matched(dir,&st)) return false;
    *prior=st;
    return true;
}

static uint64_t received, publishes;
static int64_t peak_ms;
static void counters(int fd,const char *phase) {
    struct serial_icounter_struct c={0};
    int queued=0;
    if (ioctl(fd,TIOCGICOUNT,&c) || ioctl(fd,FIONREAD,&queued)) {
        fprintf(stderr,"debug %s counters=unavailable errno=%d\n",phase,errno);
        return;
    }
    fprintf(stderr,"debug %s rx=%u queued=%d overrun=%u buf_overrun=%u frame=%u parity=%u brk=%u\n",
        phase,(unsigned)c.rx,queued,(unsigned)c.overrun,(unsigned)c.buf_overrun,
        (unsigned)c.frame,(unsigned)c.parity,(unsigned)c.brk);
}

static int collect(int fd,int dir) {
    struct stat previous={0};
    int64_t last=ms();
    if (last<0) return 1;
    int64_t next=last+PERIOD;
    bool dirty=false, first=true;
    while (!done) {
        int64_t now=ms();
        if (now<last) return 1;
        last=now;
        if (dirty && now>=next) {
            if (!publish(dir,&previous,first)) return 1;
            first=dirty=false;
            last=ms();
            if (last<now) return 1;
            publishes++;
            if (last-now>peak_ms) peak_ms=last-now;
            next=last+PERIOD;
            continue;
        }
        int wait=dirty?(int)(next-now):PERIOD;
        if (wait>100) wait=100;
        struct pollfd p={fd,POLLIN,0};
        int r=poll(&p,1,wait);
        if (r<0 && errno==EINTR) continue;
        if (!r) continue;
        if (r<0 || p.revents!=POLLIN) return 1;
        unsigned char b[8192];
        ssize_t n=read(fd,b,sizeof b);
        if (n<0 && (errno==EAGAIN || errno==EINTR)) continue;
        if (n<=0) return 1;
        received+=(uint64_t)n;
        append(b,(size_t)n);
        dirty=true;
    }
    /* No final mtime refresh. Unpublished suffix remains diagnostic-only. */
    return 0;
}

int main(int argc,char **argv) {
    if (argc!=4 || strcmp(argv[1],device) || strcmp(argv[2],"/tmp/ttyS2-debug-raw.bin") ||
        strcmp(argv[3],"3000000") || getuid()!=0 || geteuid()!=0) return 2;
    struct sigaction sa={.sa_handler=stop};
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGTERM,&sa,NULL) || sigaction(SIGINT,&sa,NULL) || sigaction(SIGHUP,&sa,NULL)) return 1;
    int dir=open(directory,O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW|O_RDONLY);
    if (dir<0 || !vacant(dir)) return 1;
    int fd=open(device,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK|O_NOCTTY);
    struct stat st;
    if (fd<0 || fstat(fd,&st) || !S_ISCHR(st.st_mode) ||
        major(st.st_rdev)!=4 || minor(st.st_rdev)!=66 ||
        flock(fd,LOCK_EX|LOCK_NB) || ioctl(fd,TIOCEXCL)) return 1;
    struct termios old={0};
    if (tcgetattr(fd,&old)) return 1;
    struct termios t=old;
    t.c_iflag=t.c_oflag=t.c_lflag=0;
    t.c_cflag &= ~(CSIZE|CSTOPB|PARENB|PARODD|CRTSCTS);
    t.c_cflag |= CS8|CREAD|CLOCAL;
    t.c_cc[VMIN]=1;
    t.c_cc[VTIME]=0;
    int rc=1;
    if (!done && !cfsetispeed(&t,B3000000) && !cfsetospeed(&t,B3000000) &&
        !tcsetattr(fd,TCSANOW,&t) && !tcgetattr(fd,&t) &&
        cfgetispeed(&t)==B3000000 && cfgetospeed(&t)==B3000000 &&
        !t.c_iflag && !t.c_lflag && !t.c_oflag && t.c_cc[VMIN]==1 && !t.c_cc[VTIME] &&
        (t.c_cflag&(CSIZE|CSTOPB|PARENB|PARODD|CRTSCTS|CREAD|CLOCAL))==(CS8|CREAD|CLOCAL))
    {
        counters(fd,"start");
        rc=collect(fd,dir);
        counters(fd,"end");
        fprintf(stderr,"debug bytes=%llu published=%llu peak_publish_ms=%lld\n",
            (unsigned long long)received,(unsigned long long)publishes,(long long)peak_ms);
    }
    if (tcsetattr(fd,TCSANOW,&old) || tcgetattr(fd,&t) ||
        t.c_iflag!=old.c_iflag || t.c_oflag!=old.c_oflag || t.c_cflag!=old.c_cflag ||
        t.c_lflag!=old.c_lflag || cfgetispeed(&t)!=cfgetispeed(&old) ||
        cfgetospeed(&t)!=cfgetospeed(&old) || memcmp(t.c_cc,old.c_cc,NCCS)) rc=1;
    if (close(fd)) rc=1;
    if (close(dir)) rc=1;
    return rc;
}
