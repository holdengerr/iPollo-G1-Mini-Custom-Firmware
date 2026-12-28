#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include "issue_reader.h"
#include <fcntl.h>
#include <linux/magic.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>

static bool number(const char **cursor,const char *end,char delim,uint64_t *value)
{
    const char *p=*cursor;
    uint64_t n=0;
    while (p<end && *p>='0' && *p<='9') {
        unsigned digit=(unsigned)(*p-'0');
        if (n>(UINT64_MAX-digit)/10) return false;
        n=n*10+digit;
        ++p;
    }
    if (p==*cursor || p==end || *p!=delim || (**cursor=='0' && p-*cursor!=1))
        return false;
    *cursor=p+1;
    *value=n;
    return true;
}

bool g1_issue_read(struct g1_issue *s,int fd,pid_t owner,uint64_t delta,uint64_t *seq)
{
    if (!s || s->failed) return false;
    s->failed=true;
    if (!seq || fd<0 || owner<=0 ||
        (s->bound?(fd!=s->fd || owner!=s->owner):delta!=0)) return false;
    struct stat st;
    struct statfs fs;
    int flags=fcntl(fd,F_GETFL);
    if (flags<0 || (flags&(O_ACCMODE|O_PATH))!=O_RDONLY ||
        fstat(fd,&st) || !S_ISREG(st.st_mode) || !st.st_ino ||
        fstatfs(fd,&fs) || fs.f_type!=SYSFS_MAGIC ||
        (s->bound && (s->fs!=(uint64_t)st.st_dev || s->ino!=(uint64_t)st.st_ino)))
        return false;
    char buf[160];
    ssize_t n=pread(fd,buf,sizeof buf,0);
    if (n<6 || (size_t)n>=sizeof buf || memcmp(buf,"G1I1 ",5)) return false;
    const char *p=buf+5,*end=buf+n;
    uint64_t probe,total,commands,faults,changes,tgid,busy;
    if (!number(&p,end,' ',&probe) || !number(&p,end,' ',&total) ||
        !number(&p,end,' ',&commands) || !number(&p,end,' ',&faults) ||
        !number(&p,end,' ',&changes) || !number(&p,end,' ',&tgid) ||
        !number(&p,end,'\n',&busy) || p!=end || busy || !probe || !total ||
        tgid!=(uint64_t)owner || commands>total) return false;
    if (s->bound) {
        if (probe!=s->probe_ns || faults!=s->faults || changes!=s->writer_changes ||
            total<s->total || commands<s->commands || commands-s->commands>1 ||
            commands-s->commands>total-s->total || commands-s->baseline!=delta)
            return false;
    } else {
        s->fs=st.st_dev; s->ino=st.st_ino; s->fd=fd; s->owner=owner;
        s->probe_ns=probe; s->baseline=commands;
        s->faults=faults; s->writer_changes=changes;
        s->bound=true;
    }
    s->total=total;
    s->commands=commands;
    s->failed=false;
    *seq=commands;
    return true;
}
