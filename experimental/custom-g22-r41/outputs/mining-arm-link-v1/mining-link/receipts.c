#define _GNU_SOURCE
#include "pool.h"
#include "stage_d_host_math.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/* One producer per session. Never wait for storage on a pool or safety turn.
 * IDs come from the consumed pending slot, even after job-ring reuse.
 * Fixed little-endian records, with no compiler padding or borrowed pointers. */
enum { ACCEPT=1, REJECT, STALE, UNKNOWN_REPLY, FINAL, WORDS=22 };
struct record { uint32_t w[WORDS]; };
static struct {
    int file,pair[2];
    uint32_t session,seq;
    pthread_t thread;
    atomic_bool fault;
} logbook;

static void *writer(void *unused) {
    (void)unused;
    struct record r;
    for (;;) {
        ssize_t n=recv(logbook.pair[1],&r,sizeof r,MSG_TRUNC);
        if (n<0 && errno==EINTR) continue;
        if (!n) break;
        if (n!=sizeof r || write(logbook.file,&r,sizeof r)!=sizeof r || fdatasync(logbook.file)) {
            atomic_store(&logbook.fault,true);
            break;
        }
    }
    return NULL;
}
static bool path_of(char path[512],const char *ledger) {
    int n=snprintf(path,512,"%s.replies",ledger);
    return n>0 && n<512;
}
bool receipts_open(const char *ledger,uint32_t session) {
    char path[512];
    if (!session || !path_of(path,ledger) || logbook.session) return false;
    logbook.session=session;
    logbook.file=open(path,O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC|O_WRONLY,0600);
    if (logbook.file<0) return false;
    char *slash=strrchr(path,'/');
    if (!slash || slash==path) return false;
    *slash=0;
    int dir=open(path,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if (dir<0 || fsync(dir) || close(dir) ||
        socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,logbook.pair)) return false;
    return !pthread_create(&logbook.thread,NULL,writer,NULL);
}
bool receipts_ok(void) { return logbook.session && !atomic_load(&logbook.fault); }
#define SPLIT(x) (uint32_t)(x),(uint32_t)((x)>>32)
static uint64_t join(const uint32_t *w) { return w[0]|((uint64_t)w[1]<<32); }
void mining_receipt(const struct gp_receipt *r,unsigned kind) {
    struct timespec t;
    if (!receipts_ok() || r->session!=logbook.session || !r->request ||
        kind<ACCEPT || kind>FINAL || clock_gettime(CLOCK_MONOTONIC,&t)) goto failed;
    uint64_t ns=(uint64_t)t.tv_sec*1000000000+t.tv_nsec;
    struct record row={{0x31415247,++logbook.seq,kind,r->session,r->ledger_row,
        r->request,r->job,r->proof,r->epoch,r->height,r->sent_ms,SPLIT(r->pool),
        SPLIT(r->assignment),SPLIT(r->job_id),SPLIT(r->difficulty),SPLIT(ns),0}};
    row.w[21]=gl_crc((uint8_t *)row.w,21*4);
    if (send(logbook.pair[0],&row,sizeof row,MSG_NOSIGNAL|MSG_DONTWAIT)==sizeof row) return;
failed:
    atomic_store(&logbook.fault,true);
}
bool receipts_close(const struct gp_pool *p) {
    /* A complete footer is written only after settlement. */
    struct gp_receipt end={.session=logbook.session,.request=1,.job=p->accepted,
        .proof=p->rejected,.epoch=p->unknown,.difficulty=p->accepted_work};
    if (receipts_ok()) mining_receipt(&end,FINAL);
    if (shutdown(logbook.pair[0],SHUT_WR) || pthread_join(logbook.thread,NULL)) return false;
    close(logbook.pair[0]); close(logbook.pair[1]);
    return !close(logbook.file) && receipts_ok();
}

int receipts_audit(const char *ledger) {
    char path[512];
    if (!path_of(path,ledger)) return 65;
    struct pl_ledger *l=pl_open(ledger,PL_MAX,false);
    int fd=open(path,O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
    if (!l || fd<0) return 66;
    uint8_t seen[PL_MAX]={0},first[238];
    uint32_t session=0,seq=0,counts[5]={0},job=0;
    uint64_t work=0,assignment=0,last=0;
    bool final=false,distinct=false;
    struct record r;
    for (;;) {
        ssize_t n=read(fd,&r,sizeof r);
        if (!n) break;
        uint32_t *w=r.w;
        if (n!=sizeof r || final || w[0]!=0x31415247 || w[1]!=++seq ||
            w[21]!=gl_crc((uint8_t *)w,21*4) || !w[3] || !w[5] ||
            (session && session!=w[3]) || join(w+19)<last) return 65;
        session=w[3]; last=join(w+19);
        unsigned kind=w[2],index=w[4];
        if (kind==FINAL) {
            if (counts[ACCEPT]!=w[6] || counts[REJECT]+counts[STALE]!=w[7] ||
                counts[UNKNOWN_REPLY]!=w[8] || join(w+17)!=work) return 65;
            final=true;
            continue;
        }
        struct pl_record row;
        if (!kind || kind>UNKNOWN_REPLY || index>=PL_MAX || seen[index]++ ||
            !pl_get(l,index,&row) || row.verdict!=GL_ADMITTED ||
            row.job.session!=session || row.job.id!=w[6] || row.proof_id!=w[7] ||
            row.job.epoch!=w[8] || row.job.height!=w[9] || row.job.pool!=join(w+11) ||
            row.job.assignment!=join(w+13) || row.job.difficulty!=join(w+17) ||
            !g1_stage_d_cycle(row.job.work,row.proof)) return 65;
        if (kind==ACCEPT) {
            if (!counts[ACCEPT]) {
                memcpy(first,row.job.work+4,sizeof first);
                job=row.job.id; assignment=row.job.assignment;
            } else if (job!=row.job.id && assignment!=row.job.assignment &&
                       memcmp(first,row.job.work+4,sizeof first)) distinct=true;
            if (UINT64_MAX-work<row.job.difficulty) return 65;
            work+=row.job.difficulty;
        }
        counts[kind]++;
    }
    if (close(fd) || pl_close(l)) return 74;
    printf("{\"session\":%u,\"complete\":%s,\"accepted\":%u,\"difficulty\":%" PRIu64
        ",\"rejected\":%u,\"stale\":%u,\"unknown\":%u,\"distinct_accepted_headers\":%s}\n",
        session,final?"true":"false",counts[ACCEPT],work,counts[REJECT],counts[STALE],
        counts[UNKNOWN_REPLY],distinct?"true":"false");
    return final?0:75;
}
