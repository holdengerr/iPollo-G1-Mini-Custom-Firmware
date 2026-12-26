/* Derived from campaign-live-tach-v1/tach.c 4d6c4365. One observed
 * helper generation, never a grant for mining. */
#include <stdbool.h>
#include <stdint.h>

enum g1_tach_result { GT_STOP=-1, GT_PRIMING=0, GT_READY=1 };
struct g1_tach {
    /* Zero initialize, supplying these three verified, immutable inputs. */
    uint64_t boot, birth;
    uint32_t pid;
    /* Private state. One serialized owner. */
    uint64_t previous, latest, floor, checked, epoch, dev, ino;
    uint32_t rpm[4],inputs[4];
    bool bound;
    bool failed;
};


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

static bool generation(int proc,uid_t uid,uint32_t expected,uint64_t *start,
                       const char *path,const char *args,size_t size,const char *role)
{
    char buf[1024];
    struct stat st;
    if (readlinkat(proc,"exe",buf,sizeof buf)!=(ssize_t)strlen(path) ||
        memcmp(buf,path,strlen(path)) ||
        read_one(proc,"cmdline",buf,sizeof buf,uid,&st)!=(ssize_t)size ||
        memcmp(buf,args,size)) return false;
    ssize_t n=read_one(proc,"stat",buf,sizeof buf,uid,&st);
    if (n<1 || memchr(buf,0,n)) return false;
    const char *p=buf;
    uint64_t pid,birth;
    if (!number(&p,&pid,' ') || pid!=expected || strncmp(p,role,strlen(role))) return false;
    p+=strlen(role);
    if (!*p || !strchr("RSD",*p) || strncmp(p+1," 1 ",3)) return false;
    p+=4;
    for (int field=5;field<22;field++) {
        p=strchr(p,' ');
        if (!p) return false;
        ++p;
    }
    if (!number(&p,&birth,' ') || !birth || (*start && birth!=*start)) return false;
    *start=birth;
    return true;
}

static bool identity(int proc,uid_t uid,struct g1_tach *s) {
    return generation(proc,uid,s->pid,&s->birth,exe,argv_bytes,sizeof argv_bytes,
                      "(custom-fantach) ");
}

static bool cooling_generation(int root,uid_t uid,uint32_t pid,uint64_t *start) {
    static const char owner[]="/usr/bin/g1-cooling";
    char path[48];
    snprintf(path,sizeof path,"proc/%u",pid);
    int proc=openat(root,path,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if (proc<0) return false;
    bool valid=generation(proc,uid,pid,start,owner,owner,sizeof owner,"(g1-cooling) ");
    return !close(proc) && valid;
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

/* Match metadata only. No value file is opened by the observer.
 * The pinned helper retains its four sequentially opened inputs. */
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
static bool input_flags(int proc,uid_t uid,unsigned fd) {
    char path[40],buf[512];
    struct stat st;
    snprintf(path,sizeof path,"fdinfo/%u",fd);
    ssize_t n=read_one(proc,path,buf,sizeof buf,uid,&st);
    if (n<1 || memchr(buf,0,n)) return false;
    char *p=strstr(buf,"\nflags:");
    if (!p) return false;
    p+=7;
    while (*p==' ' || *p=='\t') p++;
    if (*p<'0' || *p>'7') return false;
    char *end;
    errno=0;
    unsigned long flags=strtoul(p,&end,8);
    return !errno && *end=='\n' && !(flags&(O_ACCMODE|O_PATH));
}
static bool tach_inputs(int root,int proc,uid_t uid,struct g1_tach *s) {
    static const unsigned gpio[]={17,16,21,20};
    struct stat expected[4];
    char path[64];
    for (unsigned i=0;i<4;i++) {
        snprintf(path,sizeof path,"sys/class/gpio/gpio%u/value",gpio[i]);
        if (fstatat(root,path,&expected[i],AT_SYMLINK_NOFOLLOW) ||
            !S_ISREG(expected[i].st_mode) || expected[i].st_uid!=uid) return false;
        for (unsigned j=0;j<i;j++)
            if (expected[j].st_dev==expected[i].st_dev &&
                expected[j].st_ino==expected[i].st_ino) return false;
    }
    int fd=openat(proc,"fd",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if (fd<0) return false;
    DIR *dir=fdopendir(fd);
    if (!dir) { close(fd); return false; }
    unsigned count=0,mask=0,found[4]={0};
    bool ok=true;
    while (ok) {
        errno=0;
        struct dirent *entry=readdir(dir);
        if (!entry) { ok=!errno; break; }
        const char *name=entry->d_name;
        if (!strcmp(name,".") || !strcmp(name,"..")) continue;
        uint64_t id;
        const char *pos=name;
        if (++count>64 || !number(&pos,&id,0) || id>INT32_MAX) { ok=false; break; }
        struct stat actual;
        if (fstatat(fd,name,&actual,0)) {
            /* The helper briefly opens a temporary publication file. */
            if (errno==ENOENT) continue;
            ok=false;
            break;
        }
        for (unsigned i=0;i<4;i++) {
            if (actual.st_dev!=expected[i].st_dev || actual.st_ino!=expected[i].st_ino) continue;
            if ((mask&(1u<<i)) || !input_flags(proc,uid,(unsigned)id)) { ok=false; break; }
            mask|=1u<<i;
            found[i]=(unsigned)id;
        }
    }
    if (closedir(dir) || !ok || mask!=15) return false;
    for (unsigned i=0;i<4;i++) {
        if ((i && found[i]<=found[i-1]) || (s->bound && found[i]!=s->inputs[i])) return false;
        snprintf(path,sizeof path,"fd/%u",found[i]);
        struct stat last;
        if (fstatat(proc,path,&last,0) || last.st_dev!=expected[i].st_dev ||
            last.st_ino!=expected[i].st_ino) return false;
    }
    memcpy(s->inputs,found,sizeof found);
    s->bound=true;
    return true;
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
    bool ok=identity(proc,uid,s) && tach_inputs(root,proc,uid,s);
    ssize_t n=ok?read_one(root,"tmp/custom-fan-rpm.txt",buf,sizeof buf,uid,&st):-1;
    ok=n>0 && st.st_size==n && !memchr(buf,0,n) && identity(proc,uid,s);
    if (close(proc) || !ok) return false;
    time_t wall=time(NULL);
    return record(s,buf,&st,start,monotonic_ms(),wall);
}


#include <errno.h>
#define TACH_LOSS 0x20000000u
#define RESTARTED 0x40000000u
#define HISTORY_ERROR 0x80000000u

static bool sample(int root,uid_t uid,struct g1_tach *s) {
    char pidbuf[32];
    struct stat st;
    ssize_t n=read_one(root,"var/run/g1-tach.pid",pidbuf,sizeof pidbuf,uid,&st);
    if (n<=0 || st.st_size!=n || memchr(pidbuf,0,n)) return false;
    if (pidbuf[n-1]=='\n') pidbuf[--n]=0;
    const char *p=pidbuf;
    uint64_t pid;
    if (!number(&p,&pid,0) || pid<=1 || pid>INT32_MAX || (s->pid && s->pid!=pid)) return false;
    s->pid=(uint32_t)pid;
    if (!s->birth) {
        char path[48];
        snprintf(path,sizeof path,"proc/%u",s->pid);
        int proc=openat(root,path,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
        if (proc<0) return false;
        bool ok=identity(proc,uid,s) && tach_inputs(root,proc,uid,s);
        if (close(proc) || !ok) return false;
    }
    return acquire(s,root,uid);
}

/* Volatile lock inode survives service respawn. Empty or interrupted prior
 * record is a fault. A restart is always visible even after a clean record. */
static unsigned history(int fd,bool fresh) {
    if (fresh) return 0;
    unsigned pair[2];
    struct stat st;
    if (fstat(fd,&st) || st.st_size!=sizeof pair ||
        pread(fd,pair,sizeof pair,0)!=sizeof pair || pair[0]!=~pair[1])
        return HISTORY_ERROR|RESTARTED;
    return pair[0]|RESTARTED;
}
static bool save_history(int fd,unsigned bits) {
    unsigned pair[2]={bits,~bits};
    return pwrite(fd,pair,sizeof pair,0)==sizeof pair && !ftruncate(fd,sizeof pair);
}

/* Order only. The four tach inputs have no established PWM pairing.
 * Require a strictly later millisecond bin even when both stamps round down. */
static bool after_request(const struct g1_tach *s,unsigned failure,
                          uint64_t begin,uint64_t end,uint64_t now) {
    return !failure && begin && end>=begin && s->floor>end &&
        s->checked>=s->floor && now>=s->checked && now-s->checked<=MAX_CHECK &&
        now-s->floor<MAX_AGE && !s->failed;
}

#include "inhibit_paths.h"
/* Confirm visible legacy launch paths even when a writable overlay is
 * present. This check alone cannot exclude an already running process. */
static bool legacy_inhibited(int root,uid_t uid) {
    const unsigned count=sizeof inhibited/sizeof inhibited[0];
    for (unsigned i=0;i<count;i++) {
        char data[512];
        struct stat st;
        ssize_t n=read_one(root,inhibited[i][0],data,sizeof data,uid,&st);
        if (n<1 || (i>=count-bridge_count && (st.st_mode&0111)) || n!=st.st_size || n!=(ssize_t)strlen(inhibited[i][1]) ||
            memcmp(data,inhibited[i][1],n)) return false;
    }
    return true;
}
