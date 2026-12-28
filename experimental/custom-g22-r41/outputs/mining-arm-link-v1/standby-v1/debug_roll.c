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
#include <sys/socket.h>
#include <stdlib.h>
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

static pid_t owner;
static int64_t expires;
static bool arm(const char *boot,const char *window) {
    struct ucred peer;
    socklen_t n=sizeof peer;
    int type;
    socklen_t size=sizeof type;
    struct stat log;
    int64_t now=ms();
    if (now<0 || strlen(boot)!=36 || strlen(window)>6 ||
        strspn(window,"0123456789")!=strlen(window) ||
        getsockopt(3,SOL_SOCKET,SO_TYPE,&type,&size) || type!=SOCK_SEQPACKET ||
        getsockopt(3,SOL_SOCKET,SO_PEERCRED,&peer,&n) || n!=sizeof peer ||
        peer.pid<=1 || peer.pid!=getppid() || peer.uid!=geteuid() ||
        fstat(2,&log) || !S_ISREG(log.st_mode)) return false;
    long limit=strtol(window,NULL,10);
    if (limit<1000 || limit>120000) return false;
    int fd=open("/proc/sys/kernel/random/boot_id",O_RDONLY|O_CLOEXEC);
    if (fd<0) return false;
    char b[38];
    ssize_t got=read(fd,b,sizeof b);
    if (close(fd) || got!=37 || b[36]!='\n' || memcmp(b,boot,36)) return false;
    expires=now+limit;
    owner=peer.pid;
    return true;
}
static bool live(void) {
    int64_t now=ms();
    return !done && now>=0 && now<expires && getppid()==owner;
}
static int collect(int fd,int dir) {
    struct stat previous={0};
    int64_t last=ms();
    if (last<0) return 1;
    int64_t next=last+PERIOD;
    bool dirty=false, first=true;
    /* Negative diagnostic only. The initial I occurs nowhere else in this
     * original startup marker. Keep partial matches across read boundaries. */
    static const unsigned char boot[]="I2C Speed at 00";
    size_t matched=0;
    bool warned=false;
    if (owner && (!live() || send(3,"R",1,MSG_NOSIGNAL|MSG_DONTWAIT)!=1)) return 4;
    while (!done) {
        if (owner) {
            char c;
            if (!live()) return 4;
            ssize_t count=recv(3,&c,1,MSG_DONTWAIT|MSG_TRUNC);
            if (count==1 && c=='S') {
                struct pollfd uart={fd,POLLIN,0};
                return poll(&uart,1,0)<0 || (uart.revents & ~POLLIN) ? 4 : 0;
            }
            if (count>=0 || (errno!=EAGAIN && errno!=EWOULDBLOCK)) return 4;
        }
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
        struct pollfd p[2]={{fd,POLLIN,0},{3,POLLIN,0}};
        int r=poll(p,owner?2:1,wait);
        if (r<0 && errno==EINTR) continue;
        if (r>0 && (p[0].revents & ~POLLIN)) return 1;
        if (!r || (r>0 && owner && p[1].revents)) continue;
        if (r<0 || p[0].revents!=POLLIN) return 1;
        unsigned char b[8192];
        ssize_t n=read(fd,b,sizeof b);
        if (n<0 && (errno==EAGAIN || errno==EINTR)) continue;
        if (n<=0) return 1;
        if (owner && !warned) {
            for (ssize_t i=0;i<n;i++) {
                matched=b[i]==boot[matched]?matched+1:(size_t)(b[i]==boot[0]);
                if (matched==sizeof boot-1) {
                    if (send(3,"B",1,MSG_NOSIGNAL|MSG_DONTWAIT)!=1) return 4;
                    warned=true;
                    break;
                }
            }
        }
        received+=(uint64_t)n;
        append(b,(size_t)n);
        dirty=true;
    }
    /* No final mtime refresh. Unpublished suffix remains diagnostic-only. */
    return owner?4:0;
}

int main(int argc,char **argv) {
    bool rolling=argc==5 && !strcmp(argv[4],"rolling");
    if (getuid()!=0 || geteuid()!=0 || (!rolling &&
        (argc!=4 || strcmp(argv[1],device) || strcmp(argv[3],"3000000"))) ||
        strcmp(argv[rolling?1:2],"/tmp/ttyS2-debug-raw.bin") ||
        (rolling && !arm(argv[2],argv[3]))) return 2;
    struct sigaction sa={.sa_handler=stop};
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGTERM,&sa,NULL) || sigaction(SIGINT,&sa,NULL) || sigaction(SIGHUP,&sa,NULL)) return 1;
    int dir=open(directory,O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW|O_RDONLY);
    if (dir<0 || !vacant(dir) || (owner && !live())) return 1;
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
    if (fflush(stderr) || ferror(stderr)) rc=1;
    if (owner && !rc && (!live() || send(3,"C",1,MSG_NOSIGNAL|MSG_DONTWAIT)!=1)) return 4;
    return rc;
}
