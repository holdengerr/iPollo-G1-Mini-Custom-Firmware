#define _GNU_SOURCE
#include "uart_linux.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static bool fail(struct gu_uart *u, int error)
{
    if (u) u->failed=true;
    errno=error;
    return false;
}

bool gu_clock_ms(uint64_t *out)
{
    struct timespec t;
    if (!out || clock_gettime(CLOCK_MONOTONIC,&t) || t.tv_sec<0 ||
        (uint64_t)t.tv_sec>(UINT64_MAX-999)/1000) return false;
    *out=(uint64_t)t.tv_sec*1000+(unsigned)t.tv_nsec/1000000;
    return true;
}

static bool same(const struct gu_uart *u)
{
    struct stat s;
    return u && u->owned && u->pid==getpid() && !fstat(u->fd,&s) &&
           S_ISCHR(s.st_mode) && s.st_rdev==u->device &&
           s.st_dev==u->fs && s.st_ino==u->inode;
}

bool gu_current(struct gu_uart *u)
{
    if (!u || u->failed || !same(u)) return fail(u,EBADF);
    int ex=0, flags=fcntl(u->fd,F_GETFL), bits=fcntl(u->fd,F_GETFD);
    if (flags<0 || bits<0 || ioctl(u->fd,TIOCGEXCL,&ex)) return fail(u,errno);
    if ((flags&(O_ACCMODE|O_NONBLOCK))!=(O_RDWR|O_NONBLOCK) ||
        !(bits&FD_CLOEXEC) || !ex) return fail(u,EPERM);
    struct termios t;
    if (tcgetattr(u->fd,&t)) return fail(u,errno);
    tcflag_t mask=CSIZE|PARENB|PARODD|CSTOPB|CRTSCTS|CREAD|CLOCAL;
    if (t.c_iflag || t.c_oflag || t.c_lflag || (t.c_cflag&mask)!=(CS8|CREAD|CLOCAL) ||
        t.c_cc[VMIN] || t.c_cc[VTIME] || cfgetispeed(&t)!=B4000000 ||
        cfgetospeed(&t)!=B4000000) return fail(u,EPROTO);
    return true;
}

/* Queue length alone does not include a shift register. An unsupported
 * line-status ioctl is a hard failure, including on a normal PTY. */
static int transmitter(struct gu_uart *u,uint64_t *stamp)
{
    int queued=-1,lsr=0;
    if (ioctl(u->fd,TIOCOUTQ,&queued)) return fail(u,errno),-1;
    if (queued<0) return fail(u,EIO),-1;
    if (queued) return 0;
    if (ioctl(u->fd,TIOCSERGETLSR,&lsr)) return fail(u,errno),-1;
    if (!(lsr&TIOCSER_TEMT)) return 0;
    return gu_clock_ms(stamp) ? 1 : (fail(u,errno),-1);
}

int gu_idle(struct gu_uart *u,uint64_t *stamp)
{
    if (!stamp || !gu_current(u)) return -1;
    return transmitter(u,stamp);
}

bool gu_close(struct gu_uart *u)
{
    if (!same(u)) return fail(u,EBADF);
    int err=0;
    if (u->configured && tcsetattr(u->fd,TCSANOW,&u->saved)) err=errno;
    if (ioctl(u->fd,TIOCNXCL) && !err) err=errno;
    if (close(u->fd) && !err) err=errno;
    u->owned=false;
    u->fd=-1;
    return err ? fail(u,err) : true;
}

static bool acquire(struct gu_uart *u, const char *path, dev_t expected,
                    gu_custody check, void *ctx)
{
    struct stat s;
    if (!u || u->owned || u->failed || u->pid || !expected || !check ||
        !check(ctx,expected,-1)) return fail(u,EPERM);
    if (lstat(path,&s)) return fail(u,errno);
    if (!S_ISCHR(s.st_mode) || s.st_rdev!=expected) return fail(u,ENODEV);
    int fd=open(path,O_RDWR|O_NOFOLLOW|O_NOCTTY|O_NONBLOCK|O_CLOEXEC);
    if (fd<0) return fail(u,errno);
    *u=(struct gu_uart){.fd=fd,.device=expected,.fs=s.st_dev,.inode=s.st_ino,
                       .pid=getpid(),.owned=true};
    int ex=0;
    if (!same(u) || ioctl(fd,TIOCGEXCL,&ex) || ex || ioctl(fd,TIOCEXCL)) {
        int error=ex ? EBUSY : (errno ? errno : EBADF);
        close(fd);
        u->owned=false;
        u->fd=-1;
        return fail(u,error);
    }
    if (!check(ctx,expected,fd)) { errno=EBUSY; goto reject; }
    if (tcgetattr(fd,&u->saved)) goto reject;
    uint64_t at;
    int rc=transmitter(u,&at);
    if (rc<0) goto reject;
    if (!rc) { errno=EBUSY; goto reject; }
    struct termios t=u->saved;
    t.c_iflag=t.c_oflag=t.c_lflag=0;
    t.c_cflag=CS8|CREAD|CLOCAL;
    t.c_cc[VMIN]=t.c_cc[VTIME]=0;
    int n=-1;
    if (ioctl(fd,FIONREAD,&n)) goto reject;
    if (n) { errno=EBUSY; goto reject; }
    u->configured=true;
    if (cfsetispeed(&t,B4000000) || cfsetospeed(&t,B4000000) ||
        tcsetattr(fd,TCSANOW,&t)) goto reject;
    rc=gu_idle(u,&at);
    if (rc<0 || ioctl(fd,FIONREAD,&n)) goto reject;
    if (!rc || n || !check(ctx,expected,fd)) { errno=EBUSY; goto reject; }
    return true;
reject: {
    int error=errno;
    if (!gu_close(u)) return false;
    return fail(u,error);
}
}

bool gu_open(struct gu_uart *u,dev_t expected,gu_custody check,void *ctx)
{
    return acquire(u,"/dev/ttyS1",expected,check,ctx);
}

static bool bound_owner(struct gu_uart *u)
{
    const struct nr *r=u?u->reactor:NULL;
    return r && !u->failed && r->ops.ctx==u && r->gate.attached && !r->fault &&
           r->uart_in==u->fd && r->uart_out==u->fd && r->gate.supervisor.host &&
           r->gate.supervisor.host->serial.session==u->session;
}

static int empty(void *ctx,struct nr_receipt *out)
{
    struct gu_uart *u=ctx;
    if (!out || !bound_owner(u)) return fail(u,EINVAL),-1;
    struct nr *r=u->reactor;
    if (!r->drain_by || !r->gate.serial.draining || u->last_empty==UINT64_MAX ||
        r->frame!=u->last_empty+1) return fail(u,EPROTO),-1;
    uint64_t at;
    int rc=gu_idle(u,&at);
    if (rc!=1) return rc;
    if (at<r->stats.last_write_ms || at>=r->drain_by) return fail(u,ETIMEDOUT),-1;
    *out=(struct nr_receipt){.session=u->session,.frame=r->frame,.observed_ms=at};
    u->last_empty=r->frame;
    return 1;
}

static bool gu_seed(void *ctx,uint8_t bytes[8])
{
    struct gu_uart *u=ctx;
    if (!bytes || !bound_owner(u) || !gu_current(u)) return fail(u,EPERM);
    ssize_t n=getrandom(bytes,8,GRND_NONBLOCK);
    return n==8 ? true : fail(u,n<0 ? errno : EIO);
}

bool gu_attach(struct gu_uart *u,struct nr *r,struct scheduler *s,
               int pool,struct nr_ops ops)
{
    if (!r || !s || !s->host || r->gate.supervisor.host!=s->host ||
        !s->host->serial.session || !u || u->reactor ||
        r->frame || r->drain_by || r->gate.attached || !gu_current(u))
        return fail(u,EINVAL);
    u->reactor=r;
    u->session=s->host->serial.session;
    ops.ctx=u;
    ops.empty=empty;
    ops.seed=gu_seed;
    if (!nr_attach(r,s,u->fd,u->fd,pool,&ops)) return fail(u,EPROTO);
    return true;
}
