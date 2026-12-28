/* Linux, after protection and reap only. Caller owns a private, writable
 * per-run directory. Never run within a watchdog or transfer deadline. */
#ifndef G1_RAIL_EXPORT_H
#define G1_RAIL_EXPORT_H
#include "rail_report.h"
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <inttypes.h>
static inline bool rail_export(int dir,const struct rail_archive *a) {
    if (dir<3 || !a || (a->match!=RAIL_MATCH && a->match!=RAIL_OTHER)) return false;
    const struct rail_report *r=&a->first;
    const struct rail_fault *f=&r->fault;
    if (!r->epoch || !r->generation || !r->session ||
        f->reason<=RR_NONE || f->reason>RR_CONFIRM) return false;
    char name[100],tmp[110],line[2048];
    int n=snprintf(name,sizeof name,"rail-%" PRIu64 "-%" PRIu64 "-%" PRIu32 ".json",
                   r->epoch,r->generation,r->session);
    if (n<=0 || (size_t)n>=sizeof name) return false;
    n=snprintf(tmp,sizeof tmp,"%s.partial",name);
    if (n<=0 || (size_t)n>=sizeof tmp) return false;
    char base[12]="null",first[12]="null",word[12]="null";
    if (f->baseline_complete) snprintf(base,sizeof base,"%u",f->baseline_word);
    if (f->first_complete) snprintf(first,sizeof first,"%u",f->first_word);
    if (f->confirmation.present && f->confirmation.complete)
        snprintf(word,sizeof word,"%u",f->confirmation.word);
    /* Decimal strings preserve 64-bit values in browser clients. */
    n=snprintf(line,sizeof line,
        "{\"schema\":1,\"admission\":\"%s\",\"epoch\":\"%" PRIu64
        "\",\"generation\":\"%" PRIu64 "\",\"session\":%" PRIu32
        ",\"reason\":%u,\"phase\":%u,\"step\":%u,\"returned\":%d,\"errno\":%d,"
        "\"prior_total\":\"%" PRIu64 "\",\"prior_commands\":\"%" PRIu64
        "\",\"issue_ns\":[\"%" PRIu64 "\",\"%" PRIu64
        "\"],\"fetch_ns\":[\"%" PRIu64 "\",\"%" PRIu64
        "\"],\"baseline\":%s,\"first\":%s,\"confirmation\":{\"attempted\":%u,"
        "\"present\":%d,\"address\":%u,\"expected\":%u,\"word\":%s,"
        "\"pointer_rc\":%d,\"pointer_errno\":%d,\"read_rc\":%d,\"read_errno\":%d,"
        "\"clock_errno\":%d,\"reason\":%u,\"pointer_ns\":[\"%" PRIu64 "\",\"%" PRIu64
        "\"],\"read_ns\":[\"%" PRIu64 "\",\"%" PRIu64 "\"]}}\n",
        a->match==RAIL_MATCH?"match":"other",r->epoch,r->generation,r->session,
        (unsigned)f->reason,f->last_phase,f->step,f->returned,f->error,
        f->prior_total,f->prior_commands,f->issue_begin_ns,f->issue_end_ns,
        f->fetch_begin_ns,f->fetch_end_ns,base,first,f->confirmation_words,
        f->confirmation.present,f->confirmation.address,f->confirmation.expected,word,
        f->confirmation.pointer_rc,f->confirmation.pointer_errno,
        f->confirmation.read_rc,f->confirmation.read_errno,f->confirmation.clock_errno,
        f->confirmation.reason,f->confirmation.pointer_ns,f->confirmation.pointer_end_ns,
        f->confirmation.read_ns,f->confirmation.read_end_ns);
    if (n<=0 || (size_t)n>=sizeof line) return false;
    int fd=openat(dir,tmp,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
    if (fd<0) return false;
    bool ok=write(fd,line,(size_t)n)==n && !fsync(fd);
    if (close(fd)) ok=false;
    if (ok) ok=!linkat(dir,tmp,dir,name,0);
    if (unlinkat(dir,tmp,0)) ok=false;
    return !fsync(dir) && ok;
}
#endif
