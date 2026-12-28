#ifndef G1_SD_INITIAL_H
#define G1_SD_INITIAL_H
#include "../campaign-issue-reader-v1/issue_reader.h"
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <linux/magic.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>

/* Passive pre-transfer state only. Never pass an empty record into
 * active rail service. No observed writer exists until the first pair. */
static inline bool sd_empty_history(const struct g1_issue *h) {
    return h->bound && !h->failed && h->probe_ns && h->ino && h->fd>2 &&
        !h->owner && !h->total && !h->commands && !h->baseline &&
        !h->writer_changes && !h->faults;
}
static inline bool sd_empty_read(const struct g1_issue *h) {
    struct stat st;
    struct statfs fs;
    if (!sd_empty_history(h)) return false;
    int flags=fcntl(h->fd,F_GETFL);
    if (flags<0 || (flags&(O_PATH|O_ACCMODE))!=O_RDONLY ||
        fcntl(h->fd,F_GETFD)!=FD_CLOEXEC || fstat(h->fd,&st) ||
        !S_ISREG(st.st_mode) || st.st_uid || (st.st_mode&07777)!=0400 ||
        st.st_dev!=h->fs || st.st_ino!=h->ino ||
        fstatfs(h->fd,&fs) || fs.f_type!=SYSFS_MAGIC) return false;
    char expected[64],raw[64];
    int n=snprintf(expected,sizeof expected,"G1I1 %llu 0 0 0 0 0 0\n",
                   (unsigned long long)h->probe_ns);
    return n>0 && (size_t)n<sizeof raw && pread(h->fd,raw,sizeof raw,0)==n &&
        !memcmp(raw,expected,(size_t)n);
}
static inline bool sd_first_pair(const struct g1_issue *h,const struct g1_issue *next,pid_t worker) {
    return h->bound && !h->failed && next->bound && !next->failed &&
        worker>0 && next->owner==worker && h->owner!=worker &&
        (h->total ? h->owner>0 && h->writer_changes<h->total : sd_empty_history(h)) &&
        h->total<=UINT64_MAX-2 && next->total==h->total+2 &&
        next->fd==h->fd && next->fs==h->fs && next->ino==h->ino &&
        next->probe_ns==h->probe_ns && next->commands==h->commands &&
        next->faults==h->faults && next->writer_changes==h->writer_changes+(h->total!=0);
}
#endif
