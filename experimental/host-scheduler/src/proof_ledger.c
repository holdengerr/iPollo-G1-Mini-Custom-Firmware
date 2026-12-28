#define _POSIX_C_SOURCE 200809L
#include "proof_ledger.h"
#include <errno.h>
#include <sys/socket.h>
#include <pthread.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

/* Big-endian fixed-width records. Never serialize C padding or pointers. */
_Static_assert(GL_WORK == 260 && GL_RESULT == 186, "wire format changed");
struct entry {
    struct pl_record r;
    unsigned by_id, by_job, by_proof; /* slot index + 1, zero is absent */
};
struct pl_ledger {
    int fd;
    unsigned count, limit;
    uint32_t tail;
    bool failed;
    struct writer *writer;
    struct entry entries[];
};

static uint32_t get(const uint8_t *p)
{
    return ((uint32_t)p[0]<<24) | ((uint32_t)p[1]<<16) | ((uint32_t)p[2]<<8) | p[3];
}
static void put(uint8_t *p, uint32_t x)
{
    p[0]=x>>24; p[1]=x>>16; p[2]=x>>8; p[3]=x;
}
static uint64_t get64(const uint8_t *p) { return ((uint64_t)get(p)<<32) | get(p+4); }
static void put64(uint8_t *p, uint64_t x) { put(p,x>>32); put(p+4,(uint32_t)x); }

static uint32_t checksum(const uint8_t *p, unsigned n)
{
    uint32_t v = UINT32_MAX;
    while (n--) {
        v ^= *p++;
        for (unsigned i=0; i<8; ++i) v = (v>>1) ^ ((v&1u) ? 0xedb88320u : 0);
    }
    return ~v;
}

static bool valid(const struct ad_job *j, uint32_t id, const uint8_t *proof)
{
    return j && j->started && j->session && j->id && j->pool && j->assignment &&
           j->epoch && j->height && j->difficulty && id &&
           gl_inner(j->work, GL_WORK) && gl_inner(proof, GL_RESULT);
}

static void encode(uint8_t *b, const struct pl_record *r, unsigned seq, uint32_t prev)
{
    const struct ad_job *j = &r->job;
    put(b,seq); put(b+4,prev); put64(b+8,j->pool); put64(b+16,j->assignment);
    put(b+24,j->session); put(b+28,j->id); put(b+32,j->epoch); put(b+36,j->height);
    put(b+40,j->deadline_ms); put64(b+44,j->difficulty); put(b+52,r->proof_id);
    put(b+56,r->verdict);
    memcpy(b+60,j->work,GL_WORK);
    memcpy(b+320,r->proof,GL_RESULT);
    b[506] = 1; /* confirmed start */
    b[507] = 0;
    put(b+508,checksum(b,508));
}

static bool decode(const uint8_t *b, struct pl_record *r)
{
    if (b[506]!=1 || b[507] || get(b+508)!=checksum(b,508) ||
        (get(b+56)!=GL_ADMITTED && get(b+56)!=GL_DUP)) return false;
    struct ad_job *j = &r->job;
    j->pool=get64(b+8); j->assignment=get64(b+16);
    j->session=get(b+24); j->id=get(b+28); j->epoch=get(b+32); j->height=get(b+36);
    j->deadline_ms=get(b+40); j->difficulty=get64(b+44); j->started=true;
    r->proof_id=get(b+52); r->verdict=(enum gl_verdict)get(b+56);
    r->release=PL_HISTORICAL;
    memcpy(j->work,b+60,GL_WORK);
    memcpy(r->proof,b+320,GL_RESULT);
    return valid(j,r->proof_id,r->proof);
}

static bool same_job(const struct ad_job *a, const struct ad_job *b)
{
    return a->session==b->session && a->id==b->id && a->pool==b->pool &&
           a->assignment==b->assignment && a->epoch==b->epoch && a->height==b->height &&
           a->deadline_ms==b->deadline_ms && a->difficulty==b->difficulty &&
           !memcmp(a->work,b->work,GL_WORK);
}

/* Three open-addressed indexes share storage with the rows. Hash collisions
 * always require full-key comparison. Never evict a terminal receipt. */
struct locations { unsigned *id, *job, *proof; };
static enum gl_verdict classify(struct pl_ledger *l, const struct pl_record *r,
                                struct locations *loc)
{
    const struct ad_job *j = &r->job;
    unsigned n = l->limit*2;
    unsigned i = (j->session*31u + r->proof_id) % n;
    for (;;) {
        loc->id = &l->entries[i].by_id;
        if (!*loc->id) break;
        const struct pl_record *old = &l->entries[*loc->id-1].r;
        if (old->job.session==j->session && old->proof_id==r->proof_id)
            return same_job(&old->job,j) && !memcmp(old->proof,r->proof,GL_RESULT)
                   ? old->verdict : GL_BUSY;
        i=(i+1)%n;
    }
    i=(j->session*31u + j->id) % n;
    for (;;) {
        loc->job = &l->entries[i].by_job;
        if (!*loc->job) break;
        const struct ad_job *other = &l->entries[*loc->job-1].r.job;
        if (other->session==j->session && other->id==j->id) {
            if (!same_job(other,j)) return GL_BUSY;
            break;
        }
        i=(i+1)%n;
    }
    /* Physical work seed, lane metadata, chip status and link IDs are not
     * part of pool proof identity. Include the exact returned nonce. */
    i=checksum(r->proof+4,176)%n;
    for (;;) {
        loc->proof=&l->entries[i].by_proof;
        if (!*loc->proof) return GL_ADMITTED;
        const struct pl_record *old=&l->entries[*loc->proof-1].r;
        if (!memcmp(old->job.work+4,j->work+4,238) &&
            !memcmp(old->proof+4,r->proof+4,176)) return GL_DUP;
        i=(i+1)%n;
    }
}

static void remember(struct pl_ledger *l, const struct pl_record *r,
                     struct locations p, uint32_t tail)
{
    l->entries[l->count++].r = *r;
    *p.id = l->count;
    if (!*p.job) *p.job = l->count;
    if (!*p.proof) *p.proof = l->count;
    l->tail = tail;
}

static bool publish(struct pl_ledger *l, unsigned count, uint32_t tail)
{
    uint8_t h[PL_HEADER] = "G1PL0001";
    put(h+8,l->limit); put(h+12,count); put(h+16,tail); put(h+20,checksum(h,20));
    return pwrite(l->fd,h,sizeof h,0)==sizeof h && fsync(l->fd)==0;
}

static bool load(struct pl_ledger *l, off_t size)
{
    uint8_t h[PL_HEADER], b[PL_ROW];
    if (pread(l->fd,h,sizeof h,0)!=sizeof h || memcmp(h,"G1PL0001",8) ||
        get(h+8)!=l->limit || get(h+20)!=checksum(h,20) || get(h+12)>l->limit ||
        size!=(off_t)(PL_HEADER+get(h+12)*PL_ROW)) return false;
    for (unsigned i=0; i<get(h+12); ++i) {
        struct pl_record r = {0};
        struct locations p = {0};
        if (pread(l->fd,b,sizeof b,PL_HEADER+i*PL_ROW)!=sizeof b ||
            get(b)!=i+1 || get(b+4)!=l->tail || !decode(b,&r) ||
            classify(l,&r,&p)!=r.verdict || *p.id) return false;
        remember(l,&r,p,get(b+508));
    }
    return l->tail==get(h+16);
}

static bool sync_parent(const char *path)
{
    char *copy=strdup(path);
    if (!copy) return false;
    char *slash=strrchr(copy,'/');
    if (slash) slash[slash==copy ? 1 : 0]='\0';
    int fd=open(slash ? copy : ".",O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    free(copy);
    if (fd<0) return false;
    int rc=fsync(fd);
    return close(fd)==0 && rc==0;
}

struct pl_ledger *pl_open(const char *path, unsigned limit, bool create)
{
    if (!path || !*path || !limit || limit>PL_MAX) { errno=EINVAL; return NULL; }
    struct pl_ledger *l=calloc(1,sizeof *l+2*limit*sizeof(struct entry));
    if (!l) return NULL;
    l->limit=limit;
    l->fd=open(path,O_RDWR|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK|(create ? O_CREAT|O_EXCL : 0),0600);
    struct stat st;
    if (l->fd<0 || flock(l->fd,LOCK_EX|LOCK_NB) || fstat(l->fd,&st) ||
        !S_ISREG(st.st_mode) || st.st_nlink!=1 || st.st_uid!=geteuid() || (st.st_mode&077) ||
        !(create ? publish(l,0,0) : (load(l,st.st_size) && fsync(l->fd)==0)) ||
        !sync_parent(path)) {
        int saved=errno ? errno : EINVAL;
        if (l->fd>=0) close(l->fd);
        free(l);
        errno=saved;
        return NULL;
    }
    return l;
}

#include "writer.inc"

int pl_close(struct pl_ledger *l)
{
    if (!l) return -1;
    if (l->writer && !stop_writer(l)) return -1;
    int rc=close(l->fd);
    free(l);
    return rc;
}
bool pl_failed(const struct pl_ledger *l) { return !l || l->failed; }
unsigned pl_count(const struct pl_ledger *l) { return l ? l->count-pl_parked(l) : 0; }
bool pl_get(const struct pl_ledger *l, unsigned i, struct pl_record *out)
{
    if (pl_failed(l) || !out || i>=pl_count(l)) return false;
    *out=l->entries[i].r;
    return true;
}

enum gl_verdict pl_commit(void *ctx, const struct ad_job *j, uint32_t id,
                          const uint8_t proof[GL_RESULT])
{
    struct pl_ledger *l=ctx;
    if (pl_failed(l)) return GL_BUSY;
    if (!valid(j,id,proof)) goto fail;
    struct pl_record r={.job=*j,.proof_id=id};
    struct locations p={0};
    memcpy(r.proof,proof,GL_RESULT);
    struct writer *w=l->writer;
    if (pl_parked(l)) {
        struct pl_record *head=&l->entries[l->count-1].r;
        if (head->release!=PL_PENDING || !same_job(j,&head->job) ||
            head->proof_id!=id || memcmp(proof,head->proof,GL_RESULT)) goto fail;
        head->release=PL_READY;
        w->parked=false;
        return head->verdict;
    }
    if (w && w->pending) {
        if (!same_job(j,&w->record.job) || id!=w->record.proof_id ||
            memcmp(proof,w->record.proof,GL_RESULT)) goto fail;
        if (!w->done) return GL_BUSY;
        return finish_write(l,false);
    }
    r.verdict=classify(l,&r,&p);
    if (r.verdict==GL_BUSY) goto fail;
    if (w) {
        /* Only a previously released live row may retain its verdict. */
        if (*p.id) {
            if (l->entries[*p.id-1].r.release!=PL_READY) goto fail;
            return r.verdict;
        }
        if (l->count==l->limit || !start_write(l,&r,p)) goto fail;
        return GL_BUSY;
    }
    off_t offset=PL_HEADER+l->count*PL_ROW;
    struct stat st;
    if (fstat(l->fd,&st) || st.st_nlink!=1 || st.st_size!=offset) goto fail;
    if (*p.id) return r.verdict;
    if (l->count==l->limit) goto fail;
    uint8_t b[PL_ROW];
    encode(b,&r,l->count+1,l->tail);
    if (pwrite(l->fd,b,sizeof b,offset)!=sizeof b ||
        !publish(l,l->count+1,get(b+508))) goto fail;
    r.release=PL_READY;
    remember(l,&r,p,get(b+508));
    return r.verdict;
fail:
    l->failed=true;
    return GL_BUSY;
}

#define USE_ASYNC_ROWS

/* Serialized in-memory index. Restrict replies to the rows finalized in
 * this controller's lifetime. Never read a historic file as ACK evidence. */
#include "controller.h"
#include "receipt.h"

int nh_lookup(void *ctx, uint32_t session, uint32_t id, struct gl_receipt *out)
{
    const struct native_host *h=ctx;
    const struct pl_ledger *l=h->ledger;
    if (pl_failed(l) || h->failed || session!=h->host.link.session ||
        !id || h->first_row>l->count) return GL_ERROR;
    unsigned n=l->limit*2;
    unsigned pos=(session*31u+id)%n;
    for (unsigned step=0;step<n;++step) {
        unsigned found=l->entries[pos].by_id;
        if (!found) return GL_IDLE;
        if (found>l->count) return GL_ERROR;
        if (found>pl_count(l)) return GL_IDLE; /* last insertion, no live successor */
        const struct pl_record *r=&l->entries[found-1].r;
        if (r->job.session==session && r->proof_id==id) {
            if (found<=h->first_row || !r->job.started ||
                (r->verdict!=GL_ADMITTED && r->verdict!=GL_DUP)) return GL_ERROR;
#ifdef USE_ASYNC_ROWS
            if (r->release==PL_REVOKED) {
                struct gl_frame f;
                if (!h->count || !gl_read(h->pending[h->head],GL_RESULT_SIZE,&f) ||
                    f.kind!=GL_PROOF || f.id!=id || f.session!=session ||
                    f.job!=r->job.id || memcmp(f.data,r->proof,GL_RESULT)) return GL_ERROR;
                return GL_IDLE;
            }
            if (r->release!=PL_READY) return GL_ERROR;
#endif
            out->session=session;
            out->row.id=id;
            out->row.job=r->job.id;
            out->row.verdict=r->verdict;
            memcpy(out->row.data,r->proof,GL_RESULT);
            return GL_OK;
        }
        pos=(pos+1)%n;
    }
    return GL_ERROR;
}

/* The normal receiver selects the callback using a private copy of the
 * receipt cache. A replay, stale ID or cache hit cannot reach this point.
 * No persistence completion, row publication or ACK is authorized here. */
static enum gl_verdict preview_head(void *ctx,uint32_t session,uint32_t job,
                                    uint32_t id,const uint8_t *proof)
{
    struct native_host *h=ctx;
    struct pl_ledger *l=h->ledger;
    if (!ad_preview(&h->host,session,job,id,proof)) return GL_BUSY;
    const struct ad_job *j=&h->host.jobs[job%AD_JOBS];
    if (j->pool!=h->pool.pool || h->pool.generations[job%AD_JOBS]!=job ||
        !valid(j,id,proof)) return GL_BUSY;
    struct pl_record row={.job=*j,.proof_id=id};
    struct locations loc={0};
    memcpy(row.proof,proof,GL_RESULT);
    row.verdict=classify(l,&row,&loc);
    if (row.verdict==GL_ADMITTED && !*loc.id && !start_write(l,&row,loc))
        l->failed=true;
    return GL_BUSY;
}

static bool preview_frame(struct native_host *h,uint64_t now,const uint8_t *frame)
{
    struct gl_host scratch=h->host.link;
    uint32_t before=h->host.now_ms;
    h->host.now_ms=(uint32_t)now;
    uint8_t discard[GL_META];
    /* No history lookup is needed. Displaced IDs must wait for nh_process. */
    (void)gl_receive(&scratch,frame,GL_RESULT_SIZE,
                     preview_head,h,discard);
    h->host.now_ms=before;
    return !pl_failed(h->ledger);
}

bool nh_stage(struct native_host *h,uint64_t now)
{
    if (!h || !h->armed || !h->checked || !h->pool.pool ||
        h->serial.now!=now || h->serial.used) return false;
    struct pl_ledger *l=h->ledger;
    if (h->failed || pl_failed(l)) return false;
    if (!l->writer || pl_inflight(l) || l->count>=l->limit ||
        !h->count || !h->host.height || h->host.commit!=pl_commit ||
        h->host.sink!=l) return true;
    return preview_frame(h,now,h->pending[h->head]);
}

/* Keep a completed head private while the same worker persists one
 * successor. Index the head first so exact duplicates, probe collisions,
 * sequence numbers and the on-disk predecessor chain use the normal rules.
 * Only a foreground disposition can expose it to the pool or history. */
bool nh_stage_next(struct native_host *h,uint64_t now)
{
    if (!h || !h->armed || !h->checked || !h->pool.pool || h->failed ||
        h->serial.now!=now || h->serial.used || pl_failed(h->ledger)) return false;
    struct pl_ledger *l=h->ledger;
    struct writer *w=l->writer;
    if (!w || !w->pending || !w->done || w->parked || l->count+1>=l->limit ||
        h->count<2 || !h->host.height || h->host.commit!=pl_commit ||
        h->host.sink!=l || w->record.verdict!=GL_ADMITTED) return true;
    struct gl_frame first,second;
    const uint8_t *next=h->pending[(h->head+1)%GL_QUEUE];
    if (!gl_read(h->pending[h->head],GL_RESULT_SIZE,&first) ||
        first.kind!=GL_PROOF || first.session!=w->record.job.session ||
        first.job!=w->record.job.id || first.id!=w->record.proof_id ||
        memcmp(first.data,w->record.proof,GL_RESULT)) return false;
    if (!gl_read(next,GL_RESULT_SIZE,&second) || second.kind!=GL_PROOF ||
        second.session!=first.session || second.id<=first.id) return true;

    w->record.release=PL_PENDING;
    remember(l,&w->record,w->loc,w->next_tail);
    w->pending=w->done=false;
    w->parked=true;
    return preview_frame(h,now,next);
}
