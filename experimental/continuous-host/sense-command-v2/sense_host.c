#define _POSIX_C_SOURCE 200809L
#include "sense_host.h"
#include <errno.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { SESSION, SEQ, INVERSE, TEMP, PHASE, COMMANDS, CLOSE_SEQ, WORDS };
enum { BASE=0x4ce8, MAX_AGE_NS=1000000000 };

static bool stamp(struct g1_sense *s,uint64_t end,uint64_t *dst)
{
    struct timespec t;
    s->reason=G1_SENSE_TIME;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) {
        s->trace.clock_errno=errno;
        return false;
    }
    if (t.tv_sec<0 || t.tv_nsec<0 || t.tv_nsec>=MAX_AGE_NS ||
        (uint64_t)t.tv_sec>(UINT64_MAX-(uint64_t)t.tv_nsec)/MAX_AGE_NS) return false;
    *dst=(uint64_t)t.tv_sec*MAX_AGE_NS+(uint64_t)t.tv_nsec;
    if (!*dst || *dst<s->last_ns || *dst>=end) return false;
    s->last_ns=*dst;
    return true;
}

static bool word(struct g1_sense *s,unsigned index,uint64_t end,uint32_t *out)
{
    struct g1_sense_transfer *r=&s->trace.transfer[s->trace.used++];
    r->address=BASE+4*(index==CLOSE_SEQ?SEQ:index);
    r->pointer_rc=r->read_rc=-2;
    uint8_t a[4]={0,0,(uint8_t)(r->address>>8),(uint8_t)r->address},v[4];
    if (!stamp(s,end,&r->pointer_ns)) return false;
    r->pointer_rc=(int)write(s->fd,a,4);
    if (r->pointer_rc<0) r->pointer_errno=errno;
    if (!stamp(s,end,&r->pointer_end_ns)) return false;
    if (r->pointer_rc!=4) { s->reason=G1_SENSE_IO; return false; }
    if (!stamp(s,end,&r->read_ns)) return false;
    r->read_rc=(int)read(s->fd,v,4);
    if (r->read_rc<0) r->read_errno=errno;
    bool timed=stamp(s,end,&r->read_end_ns);
    if (r->read_rc==4)
        r->word=(uint32_t)v[0]<<24|(uint32_t)v[1]<<16|(uint32_t)v[2]<<8|v[3];
    if (!timed) return false;
    if (r->read_rc!=4) { s->reason=G1_SENSE_IO; return false; }
    *out=r->word;
    return true;
}

/* An odd or crossing bracket is never published. A stable bracket with
 * invalid fields is fatal even if a later pass might have looked valid. */
static bool bracket(struct g1_sense *s,uint32_t v[WORDS],uint64_t end,bool second)
{
    static const unsigned order[]={SEQ,SESSION,INVERSE,TEMP,PHASE,COMMANDS,CLOSE_SEQ};
    for (unsigned i=0;i<WORDS;i++) {
        /* A stuck COMMANDS read must not inherit PHASE twice.
         * A valid packed TEMP has bit 31 set, fatal for COMMANDS. */
        unsigned k=order[i];
        if (second && (k==PHASE || k==COMMANDS))
            k=k==PHASE ? COMMANDS : PHASE;
        if (!word(s,k,end,&v[k])) return false;
        if (k==SESSION && v[k]!=s->session) { s->reason=G1_SENSE_IDENTITY; return false; }
        if (k==SEQ || k==CLOSE_SEQ) {
            if (v[k]<s->highest) { s->reason=G1_SENSE_ORDER; return false; }
            s->highest=v[k];
        }
        if (k==COMMANDS) {
            if (v[k]<s->high_commands || (v[k]>>31)) {
                s->reason=G1_SENSE_COMMAND;
                return false;
            }
            s->high_commands=v[k];
        }
    }
    if (!v[SEQ] || (v[SEQ]&1) || v[SEQ]!=v[CLOSE_SEQ]) return true;
    uint16_t bcd=(uint16_t)v[TEMP];
    s->reason=G1_SENSE_DATA;
    if (v[INVERSE]!=~v[SEQ] || (v[TEMP]>>16)!=(uint16_t)~bcd ||
        !bcd || bcd>=0x1951 || !v[PHASE] || v[PHASE]>4) return false;
    for (unsigned i=0;i<16;i+=4) if (((bcd>>i)&15)>9) return false;
    if (v[PHASE]<s->observed_phase || (s->observed_seq==v[SEQ] &&
        (s->observed_phase!=v[PHASE] || s->observed_bcd!=bcd))) {
        s->reason=G1_SENSE_ORDER;
        return false;
    }
    s->observed_seq=v[SEQ];
    s->observed_phase=v[PHASE];
    s->observed_bcd=bcd;
    return true;
}

enum g1_sense_result g1_sense_take(struct g1_sense *s,int fd,uint64_t epoch,
                                    uint32_t session,uint64_t end)
{
    if (!s || s->failed) return G1_SENSE_FAULT;
    s->failed=true;
    s->trace=(struct g1_sense_trace){0};
    s->reason=G1_SENSE_IDENTITY;
    if (fd<0 || !epoch || !session || (s->epoch &&
        (s->epoch!=epoch || s->fd!=fd || s->session!=session))) return G1_SENSE_FAULT;
    s->fd=fd;
    s->epoch=epoch;
    s->session=session;
    if (!stamp(s,end,&s->trace.begin_ns)) return G1_SENSE_FAULT;
    if (!s->first_ns) s->first_ns=s->trace.begin_ns;
    uint64_t prior=s->floor_ns?s->floor_ns:s->first_ns;
    if (s->trace.begin_ns-prior>MAX_AGE_NS) return G1_SENSE_FAULT;
    if (prior<UINT64_MAX-MAX_AGE_NS && end>prior+MAX_AGE_NS+1)
        end=prior+MAX_AGE_NS+1;
    uint32_t a[WORDS],b[WORDS];
    if (!bracket(s,a,end,false) || !bracket(s,b,end,true) || !stamp(s,end,&s->trace.end_ns) ||
        s->trace.end_ns-prior>MAX_AGE_NS) return G1_SENSE_FAULT;
    s->failed=false;
    if (!b[CLOSE_SEQ]) { s->reason=G1_SENSE_UNPRIMED; return G1_SENSE_PRIME; }
    if ((a[SEQ]&1) || a[SEQ]!=a[CLOSE_SEQ] || memcmp(a,b,sizeof a)) {
        s->reason=G1_SENSE_BUSY;
        return G1_SENSE_PRIME;
    }
    /* Odd precedes conversion. A strictly newer stable pair therefore
     * acquired after the start of the previous stable generation. Never
     * advance the credited floor merely because a duplicate was reread. */
    if (a[SEQ]!=s->seq) {
        s->floor_ns=s->stable_ns;
        s->seq=a[SEQ];
        s->phase=a[PHASE];
        s->bcd=(uint16_t)a[TEMP];
    }
    /* A fully stable duplicate still bounds the NEXT conversion. */
    s->stable_ns=s->trace.begin_ns;
    s->commands=a[COMMANDS];
    if (!s->floor_ns) { s->reason=G1_SENSE_INITIAL; return G1_SENSE_PRIME; }
    s->reason=G1_SENSE_VALID;
    return G1_SENSE_READY;
}
