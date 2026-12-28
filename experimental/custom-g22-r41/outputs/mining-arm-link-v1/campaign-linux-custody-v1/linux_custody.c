#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include "linux_custody.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/magic.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/vfs.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { MAX_TASKS=512, MAX_FDS=8192, MAX_NS=10000000 };
struct scan {
    const struct g1_custody *owner;
    uint64_t start;
    unsigned tasks, fds, matched_tasks;
    int fd;
    pid_t pid;
};

static uint64_t ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC,&ts) || ts.tv_sec<0 ||
        (uint64_t)ts.tv_sec>(UINT64_MAX-999999999)/1000000000) return 0;
    return (uint64_t)ts.tv_sec*1000000000+(unsigned)ts.tv_nsec;
}

static bool timely(const struct scan *s)
{
    uint64_t t=ns();
    return t>=s->start && t-s->start<MAX_NS;
}

static bool node(const struct g1_custody *c,const struct stat *st)
{
    return S_ISCHR(st->st_mode) && st->st_rdev==makedev(4,65) &&
           (uint64_t)st->st_dev==c->tty_fs && (uint64_t)st->st_ino==c->tty_ino;
}

static bool bound(const struct scan *s,int proc)
{
    const struct g1_custody *c=s->owner;
    struct stat tty,exe,actual;
    siginfo_t info={0};
    char path[64];
    int n=snprintf(path,sizeof path,"%d/exe",(int)s->pid);
    if (n<=0 || (size_t)n>=sizeof path || !timely(s) ||
        !c->external.valid(c->external.ctx,s->pid,s->fd) ||
        waitid(P_PID,(id_t)s->pid,&info,WEXITED|WNOHANG|WNOWAIT) || info.si_pid ||
        fstat(c->executable,&exe) || !S_ISREG(exe.st_mode) ||
        fstatat(proc,path,&actual,0) || exe.st_dev!=actual.st_dev || exe.st_ino!=actual.st_ino ||
        lstat("/dev/ttyS1",&tty) || !node(c,&tty)) return false;
    if (s->fd<0) return true;
    n=snprintf(path,sizeof path,"%d/fd/%d",(int)s->pid,s->fd);
    return n>0 && (size_t)n<sizeof path && !fstatat(proc,path,&actual,0) && node(c,&actual);
}

static DIR *directory(int parent,const char *name)
{
    int fd=openat(parent,name,O_RDONLY|O_DIRECTORY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
    if (fd<0) return NULL;
    DIR *d=fdopendir(fd);
    if (!d) close(fd);
    return d;
}

/* Nonnegative decimal entries only. Distinguish EOF (-1) from failure (-2). */
static int next_number(DIR *d,bool root,const char **name)
{
    for (;;) {
        errno=0;
        struct dirent *e=readdir(d);
        if (!e) return errno?-2:-1;
        const char *p=e->d_name;
        if (p[0]=='.' && (!p[1] || (p[1]=='.' && !p[2]))) continue;
        if (*p<'0' || *p>'9') {
            if (root) continue;
            return -2;
        }
        int v=0;
        for (;*p;p++) {
            if (*p<'0' || *p>'9' || v>(INT_MAX-(*p-'0'))/10) return -2;
            v=v*10+(*p-'0');
        }
        *name=e->d_name;
        return v;
    }
}

/* Each worker thread normally exposes the same shared table. Require the
 * exact same slot in every one. Scan even non-leader task tables for aliases. */
static bool descriptors(struct scan *s,int parent,const char *tid,bool worker)
{
    char path[48];
    int n=snprintf(path,sizeof path,"%s/fd",tid);
    if (n<=0 || (size_t)n>=sizeof path) return false;
    DIR *d=directory(parent,path);
    if (!d) return false;
    bool seen=false;
    int fd;
    const char *name;
    while ((fd=next_number(d,false,&name))>=0) {
        struct stat st;
        if (++s->fds>MAX_FDS || !timely(s) || fstatat(dirfd(d),name,&st,0)) break;
        if (!S_ISCHR(st.st_mode) || st.st_rdev!=makedev(4,65)) continue;
        if (!worker || seen || fd!=s->fd || !node(s->owner,&st)) break;
        seen=true;
    }
    return !closedir(d) && fd==-1 && seen==(worker && s->fd>=0);
}

static bool process(struct scan *s,int proc,const char *name,int pid)
{
    char path[48];
    int n=snprintf(path,sizeof path,"%s/task",name);
    if (n<=0 || (size_t)n>=sizeof path) return false;
    DIR *d=directory(proc,path);
    if (!d) return false;
    bool leader=false;
    int tid;
    while ((tid=next_number(d,false,&name))>=0) {
        if (!tid || ++s->tasks>MAX_TASKS || !timely(s) ||
            !descriptors(s,dirfd(d),name,pid==s->pid)) break;
        if (tid==pid) leader=true;
        if (pid==s->pid) s->matched_tasks++;
    }
    return !closedir(d) && tid==-1 && leader;
}

static bool unique(struct scan *s)
{
    DIR *d=directory(AT_FDCWD,"/proc");
    if (!d) return false;
    struct statfs fs;
    int proc=dirfd(d);
    bool ok=!fstatfs(proc,&fs) && fs.f_type==PROC_SUPER_MAGIC && bound(s,proc);
    int pid=-2;
    const char *name;
    while (ok && (pid=next_number(d,true,&name))>=0)
        ok=pid && timely(s) && process(s,proc,name,pid);
    ok=ok && pid==-1 && s->matched_tasks && bound(s,proc);
    return !closedir(d) && ok && timely(s);
}

bool g1_custody_check(void *state,pid_t child,int fd)
{
    struct g1_custody *c=state;
    if (!c || c->failed) return false;
    c->failed=true;
    if (child<=1 || child==getpid() || !c->tty_ino || c->executable<0 ||
        !c->external.valid || c->checks>=3 ||
        (c->checks==0 ? fd!=-1 :
         child!=c->child || fd<=3 || (c->checks==2 && fd!=c->fd))) return false;
    struct scan s={.owner=c,.start=ns(),.fd=fd,.pid=child};
    if (!s.start || !unique(&s)) return false;
    c->child=child;
    c->fd=fd;
    c->checks++;
    c->failed=false;
    return true;
}
