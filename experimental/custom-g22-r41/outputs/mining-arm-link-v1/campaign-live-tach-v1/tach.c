#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include "tach.h"
#include "supervisor.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { MAX_AGE=12000, MAX_CHECK=1000, MIN_RPM=4000 };
static const char exe[]="/usr/bin/custom-fantach";
static const char argv_bytes[]="/usr/bin/custom-fantach\0/tmp/custom-fan-rpm.txt";

static uint64_t monotonic_ms(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t) || t.tv_sec<0) return 0;
    return (uint64_t)t.tv_sec*1000u+t.tv_nsec/1000000u;
}

static bool number(const char **ptr,uint64_t *out,char delimiter)
{
    const char *p=*ptr;
    uint64_t x=0;
    if (*p<'0'||*p>'9') return false;
    while (*p>='0' && *p<='9') {
        unsigned digit=*p++-'0';
        if (x>(UINT64_MAX-digit)/10) return false;
        x=x*10+digit;
    }
    if (*p!=delimiter) return false;
    *out=x;
    *ptr=p+1;
    return true;
}

static ssize_t read_one(int dir,const char *name,char *buf,size_t cap,uid_t uid,
                        struct stat *st)
{
    int fd=openat(dir,name,O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
    if (fd<0) return -1;
    ssize_t n=-1;
    if (!fstat(fd,st) && S_ISREG(st->st_mode) && st->st_uid==uid &&
        st->st_nlink==1 && !(st->st_mode&0022)) {
        n=read(fd,buf,cap);
        char extra;
        if (n<1 || (size_t)n==cap || read(fd,&extra,1)!=0) n=-1;
    }
    if (close(fd) || n<=0) return -1;
    buf[n]=0;
    return n;
}

static bool identity(int proc,uid_t uid,const struct g1_tach *s)
{
    char buf[1024];
    struct stat st;
    if (readlinkat(proc,"exe",buf,sizeof buf)!=(ssize_t)sizeof exe-1 ||
        memcmp(buf,exe,sizeof exe-1) ||
        read_one(proc,"cmdline",buf,sizeof buf,uid,&st)!=(ssize_t)sizeof argv_bytes ||
        memcmp(buf,argv_bytes,sizeof argv_bytes)) return false;
    ssize_t n=read_one(proc,"stat",buf,sizeof buf,uid,&st);
    if (n<1 || memchr(buf,0,n)) return false;
    const char *p=buf;
    uint64_t pid,birth;
    static const char role[]="(custom-fantach) ";
    if (!number(&p,&pid,' ') || pid!=s->pid || strncmp(p,role,sizeof role-1)) return false;
    p+=sizeof role-1;
    if (!*p || !strchr("RSD",*p) || strncmp(p+1," 1 ",3)) return false;
    p+=4;
    for (int field=5;field<22;field++) {
        p=strchr(p,' ');
        if (!p) return false;
        ++p;
    }
    return number(&p,&birth,' ') && birth==s->birth;
}

static bool record(struct g1_tach *s,const char *p,const struct stat *st,
                   uint64_t start,uint64_t end,time_t wall)
{
    uint64_t v[9];
    for(unsigned i=0;i<9;i++)
        if (!number(&p,&v[i],i==8?'\n':' ')) return false;
    if (*p || wall<=0 || !v[0] || (uint64_t)wall<v[0] || (uint64_t)wall-v[0]>=12 ||
        !start || end<start || end-start>MAX_CHECK || start<s->checked ||
        (s->checked && end-s->checked>MAX_CHECK)) return false;
    for (unsigned i=0;i<4;i++)
        if (v[i+5]>500 || v[i+1]!=25*v[i+5] || v[i+1]<MIN_RPM+25) return false;
    if (s->epoch && s->dev!=(uint64_t)st->st_dev) return false;
    if (s->epoch==v[0]) {
        if (s->ino!=(uint64_t)st->st_ino) return false;
        for (unsigned i=0;i<4;i++) if (v[i+1]!=s->rpm[i]) return false;
    } else {
        if (s->epoch>v[0] || (s->epoch && s->ino==(uint64_t)st->st_ino)) return false;
        /* One atomic rename per completed scan. When C first appears the
         * start of our last read of A precedes publication of B, hence
         * precedes all four channels in C. Polling A twice cannot prime. */
        s->floor=s->previous;
        s->previous=s->latest;
        s->epoch=v[0];
        s->dev=st->st_dev;
        s->ino=st->st_ino;
        for (unsigned i=0;i<4;i++) s->rpm[i]=(uint32_t)v[i+1];
    }
    s->latest=start;
    s->checked=end;
    return !s->floor || end-s->floor<MAX_AGE;
}

static bool acquire(struct g1_tach *s,int root,uid_t uid)
{
    if (!s->boot || !s->pid || !s->birth) return false;
    char path[48],buf[192];
    snprintf(path,sizeof path,"proc/%u",s->pid);
    uint64_t start=monotonic_ms();
    int proc=openat(root,path,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if (proc<0) return false;
    struct stat st;
    bool ok=identity(proc,uid,s);
    ssize_t n=ok?read_one(root,"tmp/custom-fan-rpm.txt",buf,sizeof buf,uid,&st):-1;
    ok=n>0 && st.st_size==n && !memchr(buf,0,n) && identity(proc,uid,s);
    if (close(proc) || !ok) return false;
    time_t wall=time(NULL);
    return record(s,buf,&st,start,monotonic_ms(),wall);
}

enum g1_tach_result g1_tach_poll(struct g1_tach *s)
{
    if (!s || s->failed) return GT_STOP;
    int root=open("/",O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    bool ok=root>=0 && acquire(s,root,0);
    if (root>=0 && close(root)) ok=false;
    if (!ok) { s->failed=true; return GT_STOP; }
    return s->floor?GT_READY:GT_PRIMING;
}

bool g1_tach_frame(struct g1_tach *s,struct sv_frame *f)
{
    if (!f) return false;
    f->flags &= ~SV_TACH;
    f->tach=0;
    memset(f->rpm,0,sizeof f->rpm);
    if (!s || s->failed || !s->floor || !s->boot || f->boot!=s->boot ||
        f->now<s->checked || f->now-s->checked>MAX_CHECK || f->now-s->floor>=MAX_AGE) {
        if (s) s->failed=true;
        return false;
    }
    f->tach=s->floor;
    /* At most one rise per channel uses the level carried across scans.
     * Preserve the published values in s. Only credit rises guaranteed
     * to have both observations inside this acquisition window. */
    for (unsigned i=0;i<4;i++) f->rpm[i]=s->rpm[i]-25;
    f->flags|=SV_TACH;
    return true;
}
