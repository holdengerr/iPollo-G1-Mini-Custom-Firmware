#include "thermal.h"

uint32_t tg_mv(uint32_t raw)
{
    return raw==0x23040000u ? 1059 : raw==0x24040000u ? 1060 : 0;
}

/* During the post-ARM request only the protection channel may arrive.
 * Check both header bytes even if split across reads. */
bool tg_post_input(const struct receiver *r,const uint8_t *p,size_t n)
{
    if (!p || !n || r->used>=24 || n>24u-r->used) return false;
    const uint8_t magic[2]={0xd5,0x77};
    for (unsigned i=0;i<2 && i<r->used+n;i++)
        if ((i<r->used?r->bytes[i]:p[i-r->used])!=magic[i]) return false;
    return true;
}

static bool halt(struct tg *g)
{
    struct sv *s=&g->supervisor;
    if (s->phase>SV_EMPTY && s->phase<SV_HOLD) {
        struct sv_frame stop=s->last;
        if (s->stop_floor>stop.now) stop.now=s->stop_floor;
        (void)sv_step(s,&stop,(struct sv_event){.kind=SV_STOP});
    }
    return false;
}

static bool independent(struct tg *g,struct sv_frame *f)
{
    struct tg_sample q={0};
    struct sv *s=&g->supervisor;
    struct receiver *r=&s->host->serial;
    if (s->phase>=SV_HOLD || !g->evidence(g->ctx,&q)) return halt(g);
    if (q.frame.now>s->stop_floor) s->stop_floor=q.frame.now;
    if (q.session!=r->session || q.bound_ms!=g->bound_ms || q.reference!=g->reference ||
        r->thermal_gaps || (r->used && r->bytes[0]==0xd5 &&
        (r->used==1 || r->bytes[1]==0x77) && q.frame.now-r->began>g->bound_ms))
        return halt(g);
    if (g->query.session && (g->query.session!=r->session ||
        !tq_tick(&g->query,q.frame.now))) return halt(g);
    *f=q.frame;
    /* Only replace the bootstrap temperature evidence after a strictly
     * newer bounded reading. Hold state and all other controls stay external. */
    if (g->selected) {
        if (r->thermal_seq!=g->selected || r->thermal_bcd!=g->bcd ||
            r->thermal_arrival<g->bound_ms ||
            r->thermal_arrival-g->bound_ms!=g->floor || g->floor<=s->arm)
            return halt(g);
        f->thermal=g->floor;
        f->sensor1=g->bcd;
        f->flags|=SV_SENSOR1;
    }
    return true;
}

bool tg_begin(struct tg *g,struct native_host *h,tg_source evidence,void *ctx,
              uint32_t budget,uint64_t end,uint32_t jobs)
{
    struct tg_sample q={0};
    if (!g || !h || g->supervisor.phase!=SV_EMPTY || !evidence) return false;
    g->evidence=evidence;
    g->ctx=ctx;
    bool ok=evidence(ctx,&q);
    if (!sv_begin(&g->supervisor,h,&q.frame,budget,end,jobs)) return false;
    if (!ok || !q.reference || q.session!=h->serial.session ||
        !q.bound_ms || q.bound_ms>=1000) return halt(g);
    g->reference=q.reference;
    g->bound_ms=q.bound_ms;
    return true;
}

bool tg_ready(const struct tg *g)
{
    const struct sv *s=&g->supervisor;
    return s->phase==SV_ACTIVE && s->host->checked && !s->host->failed &&
           g->selected && !s->host->serial.thermal_gaps;
}

static bool permission(void *ctx)
{
    struct tg *g=ctx;
    struct sv_frame f;
    return tg_ready(g) && independent(g,&f) && sv_allow(&g->supervisor,&f);
}

/* The source timestamps each immediate check. Dispatch and the supervisor
 * consume that same timestamp during the associated operation. */
static uint64_t clock_ms(void *ctx)
{
    return ((struct tg *)ctx)->supervisor.last.now;
}

bool tg_attach(struct tg *g,struct scheduler *sch,
               bool (*emit)(void *,enum output_kind,const void *,size_t),
               uint32_t ack_ms,uint32_t rail_ms)
{
    if (!tg_ready(g) || g->attached) return false;
    struct output out={g->supervisor.host,g,clock_ms,permission,emit};
    if (!sd_init(&g->serial,&out,sch,ack_ms,rail_ms)) return halt(g);
    g->attached=true;
    return true;
}

static bool event(struct tg *g,struct sv_event e)
{
    struct sv *s=&g->supervisor;
    struct sv_frame f;
    if (!independent(g,&f)) return false;
    struct receiver *r=&s->host->serial;
    uint32_t before=r->thermal_seq;
    bool active=s->phase==SV_ACTIVE;
    if (active && (e.kind==SV_REQUEST || e.kind==SV_REPLY)) {
        const struct dispatch *d=&g->serial;
        if (!g->attached || !d->core_active || f.now>=d->rail_limit ||
            (e.kind==SV_REQUEST && (d->rail_start!=e.reservation || f.now>=d->rail_by)) ||
            (e.kind==SV_REPLY && d->rail_start!=s->request))
            return halt(g);
    }
    if (!sv_step(s,&f,e)) return false;
    if (s->arm && !g->selected && f.now-s->arm>1000) return halt(g);
    struct tq_host candidate;
    bool matching=false;
    if (r->thermal_seq!=before) {
        if (g->query.session) {
            candidate=g->query;
            if (!active || !g->selected || !r->last_started ||
                !tq_sample(&candidate,f.now,r->bytes,r->size)) return halt(g);
            matching=true;
        } else if (r->size!=24) return halt(g);
        if (!s->arm || r->thermal_seq-before!=1 || r->thermal_gaps ||
            r->thermal_arrival<=g->bound_ms || r->thermal_arrival-r->began>g->bound_ms)
            return halt(g);
        uint64_t lower=r->thermal_arrival-g->bound_ms;
        if (lower>s->arm && lower>f.thermal) {
            g->selected=r->thermal_seq;
            g->bcd=r->thermal_bcd;
            g->floor=lower;
            f.sensor1=g->bcd;
            f.thermal=lower;
            f.flags|=SV_SENSOR1;
            if (!sv_step(s,&f,(struct sv_event){.kind=SV_TICK})) return false;
        } else if (g->selected) return halt(g);
        /* Otherwise this first frame is only continuity evidence. */
    }
    if (active && e.kind==SV_REPLY &&
        (!g->attached || !sd_complete(&g->serial,s->reply,f.tach,f.rpm,tg_mv(e.word),true)))
        return halt(g);
    if (g->attached && !sd_tick(&g->serial)) return halt(g);
    /* Publish a supplemental observation only after dispatch rechecks.
     * Independent evidence may have advanced during the nested check. */
    if (matching) {
        if (!tq_tick(&candidate,g->query.now)) return halt(g);
        g->query=candidate;
    }
    return true;
}

bool tg_step(struct tg *g,struct sv_event e)
{
    if (!g || g->supervisor.phase==SV_EMPTY || g->supervisor.phase>=SV_HOLD) return false;
    if (e.kind!=SV_RX || !e.n || !e.bytes) return event(g,e);
    /* End a chunk at each thermal boundary, including fragmented or batched
     * input. The model processes each byte to exercise every boundary. */
    for (size_t i=0;i<e.n;i++) {
        struct sv_event one=e;
        one.bytes=e.bytes+i;
        one.n=1;
        if (!event(g,one)) return false;
    }
    return true;
}

int tg_write(struct tg *g,const uint8_t refresh_seed[8])
{
    if (!tg_step(g,(struct sv_event){.kind=SV_TICK})) return SD_ERROR;
    if (!g->attached || !tg_ready(g) || g->supervisor.host->serial.used) return SD_WAIT;
    int rc=sd_write(&g->serial,refresh_seed);
    if (rc==SD_ERROR) halt(g);
    return rc;
}
