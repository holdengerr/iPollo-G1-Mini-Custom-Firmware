#define _GNU_SOURCE
#include "linux_io.h"
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <errno.h>

#ifndef G1_LOCK_DIR
#define G1_LOCK_DIR "/tmp"
#define LOCK_UID 0
#define LOCK_GID 0
#else
/* Isolated test directory with the invoking account as owner. */
#define LOCK_UID geteuid()
#define LOCK_GID getegid()
#endif
#define LOCK_FILE G1_LOCK_DIR "/g1m-mcu-i2c.lock"

/* Cooperative barrier only. A pending legacy opener may already own a
 * bus descriptor. Keep the independent parent scans and provider checks. */
static bool lock_path(struct stat64 *s) {
    struct stat64 dir;
    return !lstat64(G1_LOCK_DIR,&dir) && S_ISDIR(dir.st_mode) &&
        dir.st_uid==LOCK_UID && dir.st_gid==LOCK_GID &&
        ((dir.st_mode&07777)==01777 || (dir.st_mode&07777)==0700) &&
        !lstat64(LOCK_FILE,s) && s->st_dev==dir.st_dev && S_ISREG(s->st_mode) &&
        s->st_uid==LOCK_UID && s->st_gid==LOCK_GID && s->st_nlink==1 &&
        ((s->st_mode&07777)==0640 || (s->st_mode&07777)==0600);
}
static bool lock_current(const struct linux_io *l) {
    struct stat64 s,f;
    return l->lock>3 && l->lock!=l->bus && l->lock!=l->fd &&
        l->lock!=l->p.guard->channel && fcntl(l->lock,F_GETFD)==FD_CLOEXEC &&
        !fstat64(l->lock,&f) && f.st_dev==l->lock_fs && f.st_ino==l->lock_ino &&
        lock_path(&s) && s.st_dev==f.st_dev && s.st_ino==f.st_ino;
}
static bool take_lock(struct linux_io *l) {
    struct stat64 s;
    /* Require provisioning before admission. Never replace a lock inode. */
    if (!lock_path(&s)) return false;
    l->lock_fs=s.st_dev;
    l->lock_ino=s.st_ino;
    l->lock=open64(LOCK_FILE,O_RDWR|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC|O_NOCTTY);
    if (l->lock>=0 && l->lock<=3) {
        int low=l->lock;
        l->lock=fcntl(low,F_DUPFD_CLOEXEC,4);
        if (close(low)) return false;
    }
    return lock_current(l) && !flock(l->lock,LOCK_EX|LOCK_NB) && lock_current(l);
}


#include "bridge_fd.inc"

static bool lease(struct linux_io *l) {
    return l && l->pid==getpid() && !l->failed && !l->closed && l->bus>3 && lock_current(l) && adapter_fd_bridge_current(l) &&
           !l->p.guard->failed && !l->p.guard->retired && l->bus!=l->p.guard->channel &&
           l->p.guard->admission.epoch==l->p.owner->power.epoch &&
           l->p.guard->admission.generation==l->generation &&
           l->p.guard->admission.session==l->session &&
           l->p.valid(l->p.ctx,l->bus,l->generation,l->session);
}
static bool current(void *ctx,int bus) {
    struct linux_io *l=ctx;
    /* Existing transfer and runtime checks own generation failure handling.
     * This additional per-turn observation checks the cooperative lock. */
    return l && l->pid==getpid() && !l->failed && !l->closed &&
           l->bus==bus && lock_current(l) && adapter_fd_bridge_current(l);
}
static bool custody(void *ctx,dev_t tty,int fd) {
    struct linux_io *l=ctx;
    if (!lease(l) || tty!=l->p.tty || l->checks>=3) return false;
    if (!l->checks) {
        if (fd!=-1) return false;
    } else if (fd<=3 || fd==l->bus || fd!=l->uart->fd ||
               (l->checks==2 && l->fd!=fd)) return false;
    if (!uart_guard_request(l->p.guard,tty,fd,l->bus) || !lease(l)) return false;
    l->fd=fd;
    ++l->checks;
    return true;
}
static int grant(void *ctx,uint64_t gen,uint32_t id) {
    struct linux_io *l=ctx;
    if (!l || l->pid!=getpid() || l->uart || l->failed || l->closed ||
        l->p.guard->admission.epoch!=l->p.owner->power.epoch ||
        l->p.guard->admission.generation!=gen || l->p.guard->admission.session!=id) return -1;
    return uart_guard_grant(l->p.guard);
}
static bool acquire(void *ctx,struct gu_uart *u,int *bus,uint64_t gen,uint32_t id) {
    struct linux_io *l=ctx;
    if (!l || l->pid!=getpid() || l->uart || l->failed || l->closed ||
        !u || u->fd!=-1 || u->pid || u->failed || u->owned || u->reactor ||
        !bus || *bus!=-1 || !gen || !id) return false;
    l->uart=u;
    l->generation=gen;
    l->session=id;
    struct uart_guard *g=l->p.guard;
    if (!take_lock(l) || !uart_guard_consume(g) ||
        g->admission.epoch!=l->p.owner->power.epoch || g->admission.generation!=gen ||
        g->admission.session!=id || !adapter_fd_bridge_claim(l)) goto fail;
    *bus=l->bus;
    if (!lease(l) || !gu_open(u,l->p.tty,custody,l) ||
        l->checks!=3 || l->fd!=u->fd || !gu_current(u) || !lease(l)) goto fail;
    return true;
fail:
    /* No closure of a possibly live or uncertain lease on an error. The
     * controller trips and preserves the in-use marker for recovery. */
    l->failed=true;
    return false;
}
static bool recovered(void *ctx,const struct loader_tx *tx,const struct stop_ticket *t,uint64_t *at) {
    struct linux_io *l=ctx;
    return lease(l) && tx && t && at && tx->session==l->session && t->session==l->session &&
           tx->epoch==t->epoch && l->p.recover(l->p.ctx,tx,t,at) && lease(l);
}
static bool release(void *ctx,struct gu_uart *u,int *bus) {
    struct linux_io *l=ctx;
    uint64_t at;
    if (!l || l->pid!=getpid() || l->closed || l->failed) return false;
    if (!u || !bus || u!=l->uart || *bus!=l->bus || u->fd!=l->fd || !lease(l) ||
        gu_idle(u,&at)!=1 || !lease(l) || !gu_close(u) || !lease(l) ||
        !adapter_fd_bridge_drop(l,bus) || *bus!=-1 || !lock_current(l) ||
        !uart_guard_retire(l->p.guard,l->p.owner->power.epoch,l->generation,l->session) ||
        !lock_current(l) || close(l->lock)) {
        l->failed=true;
        return false;
    }
    l->closed=true;
    l->lock=l->bus=l->fd=-1;
    return true;
}
bool linux_io_bind(struct device_io *io,struct linux_io *l,const struct linux_providers *p) {
    if (!io || !l || l->pid || !p || !p->tty || !p->guard || !p->owner ||
        !p->valid || !p->recover ||
        (p->bridge.ino ? (p->claim || p->drop || !p->bridge.fs) :
                         (!p->claim || !p->drop || p->bridge.fs))) return false;
    *l=(struct linux_io){.pid=getpid(),.bus=-1,.fd=-1,.lock=-1,.p=*p};
    *io=(struct device_io){l,grant,acquire,recovered,release,current};
    return true;
}
