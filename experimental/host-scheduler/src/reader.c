#include <string.h>
#include "observe.h"
#include "link.h"

static uint32_t u32(const uint8_t *p)
{
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}

static void discard(struct obs_reader *r)
{
    if (r->pending) ++r->broken_snapshots;
    r->pending = 0;
    r->censored = 1;
}

static int invalid(struct obs_reader *r)
{
    discard(r);
    return -1;
}

static int event_ok(struct obs_event *v, const uint8_t *p)
{
    v->sequence = u32(p);
    v->turn = u32(p+4);
    v->job = u32(p+8);
    v->id = u32(p+12);
    v->event = p[16];
    v->depth = p[17];
    v->rescues = p[18];
    v->verdict = p[19];
    if (v->turn>=0x40000000u || !v->sequence || !v->job || v->event > GL_EVENTS+2 ||
        v->depth > GL_QUEUE || v->rescues > 3) return 0;
    return v->event == GL_RETIRE ? v->verdict >= GL_ADMITTED && v->verdict <= GL_DUP :
                                   !v->verdict;
}

static int consistent(const uint32_t *w)
{
    uint64_t terminal = (uint64_t)w[GL_RETIRE]+w[GL_EXPIRE]+w[GL_CLEAR_SENT];
    uint64_t ack = (uint64_t)w[OC_ACK_ADMITTED]+w[OC_ACK_STALE]+
                   w[OC_ACK_INVALID]+w[OC_ACK_DUP];
    return w[OC_DEPTH] <= w[OC_PEAK] && w[OC_PEAK] <= GL_QUEUE &&
           w[OC_JOB] && w[GL_RETIRE] == ack &&
           w[GL_EXTRACT] == w[GL_ENQUEUE] &&
           w[GL_ENQUEUE] == terminal + w[GL_CLEAR_UNSENT] + w[OC_DEPTH] &&
           w[GL_FIRST] >= terminal && w[GL_FIRST] <= terminal + w[OC_DEPTH];
}

/* A paired adapter may encode one continuous full-queue poll run by
 * its first and last logical events. Never infer continuity from a gap. */
static int expand_run(struct obs_report *out, const uint8_t *p, unsigned n)
{
    struct obs_event a,b;
    if (n<3 || n>OBS_RUN_MAX || !event_ok(&a,p+12) || !event_ok(&b,p+32) ||
        a.depth!=GL_QUEUE || b.depth!=GL_QUEUE || a.job!=b.job ||
        a.id || b.id || a.verdict || b.verdict || a.rescues!=b.rescues ||
        (n==OBS_RUN_MAX && a.event==GL_BLOCKED) ||
        (a.event!=GL_OBSERVED && a.event!=GL_BLOCKED) ||
        a.sequence>UINT32_MAX-(n-1) || b.sequence!=a.sequence+n-1) return 0;
    for (unsigned i=0;i<n;++i) {
        unsigned k=i+(a.event==GL_BLOCKED);
        struct obs_event *v=&out->events[i];
        *v=a;
        v->sequence+=i;
        v->turn+=k/2;
        v->event=(k&1u) ? GL_BLOCKED : GL_OBSERVED;
    }
    return out->events[n-1].turn==b.turn && out->events[n-1].event==b.event;
}

/* A missing event can hide a predecessor. A snapshot between events
 * does not change their logical adjacency. */
static int follows(const struct obs_event *a, const struct obs_event *b)
{
    if (!a->sequence || b->sequence-a->sequence!=1) return 1;
    if (b->turn<a->turn) return 0;
    if (b->event!=GL_BLOCKED) return 1;
    return a->event==GL_OBSERVED && a->depth==GL_QUEUE && b->depth==GL_QUEUE &&
           !a->id && !b->id && a->turn==b->turn && a->job==b->job &&
           a->rescues==b->rescues;
}

int obs_read(struct obs_reader *r, const uint8_t *p, unsigned n, struct obs_report *out)
{
    if (!r || !r->session || !out) return -1;
    memset(out, 0, sizeof *out);
    if (!p || n != OBS_BYTES || p[0] != 0xd5 || p[1] != 0x76 || p[2] != 1 ||
        gl_crc(p+2,n-4) != ((uint16_t)p[54]<<8 | p[55])) return invalid(r);
    uint32_t packet = u32(p+8);
    if (u32(p+4) != r->session || packet <= r->packet) return 0;
    uint8_t type = p[3];
    int run = (type & OBS_RUN)!=0;
    if (run) {
        type &= OBS_RUN-1;
        if (!expand_run(out,p,type)) return invalid(r);
    }
    if (p[52] > 1 || p[53] > 1 ||
        (!run && type != 1 && type != 2 && (type < 16 || type > 18))) return invalid(r);

    if (packet - r->packet > 1) {
        r->lost_packets += packet - r->packet - 1;
        discard(r);
        out->censor = 1;
    }
    r->packet = packet;
    if (p[52] || p[53]) r->censored = out->censor = 1;
    if (run || type <= 2) {
        for (unsigned i=0; i<type; ++i) {
            struct obs_event *v = &out->events[i];
            if ((!run && !event_ok(v,p+12+i*20)) || v->sequence <= r->event ||
                (v->sequence==UINT32_MAX && !p[53]) ||
                !follows(i ? &out->events[i-1] : &r->last,v) ||
                (i && v->sequence != out->events[i-1].sequence+1)) return invalid(r);
        }
        if (r->pending) {
            discard(r);
            out->censor = 1;
        }
        if (out->events[0].sequence - r->event > 1) {
            out->first_missing = r->event+1;
            out->last_missing = out->events[0].sequence-1;
            r->lost_events += out->last_missing - r->event;
            r->censored = out->censor = 1;
        }
        r->last = out->events[type-1];
        r->event = r->last.sequence;
        out->n = type;
        return 1;
    }

    uint32_t turn = u32(p+12), through = u32(p+16);
    if ((through==UINT32_MAX && !p[53]) || !turn || turn <= r->last_snapshot || through < r->event) return invalid(r);
    struct obs_snapshot *snap = &r->assembling;
    if (type == 16) {
        if (r->pending) {
            discard(r);
            out->censor = 1;
        }
        snap->turn = turn;
        snap->through = through;
    } else if (r->pending != type-16 || snap->turn != turn || snap->through != through) {
        /* Ignore detached pages, including after a lost first page. */
        discard(r);
        out->censor = 1;
        return 1;
    }
    for (unsigned i=0; i<8; ++i) snap->words[(type-16)*8+i] = u32(p+20+4*i);
    if (++r->pending == OBS_PAGES) {
        if (!consistent(snap->words)) return invalid(r);
        out->snapshot = *snap;
        out->snapshot_ok = 1;
        r->pending = 0;
        r->last_snapshot = turn;
    }
    return 1;
}
