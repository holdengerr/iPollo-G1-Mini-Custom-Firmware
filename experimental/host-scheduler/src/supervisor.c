#include "thermal.h"
#include <string.h>

enum { SETTLE=250, ALARM=2000, PAUSE=5000, CHECK=1000, PAIR_LIMIT=10000,
       ARM_LIMIT=3000, START_LIMIT=3000, MAX_BUDGET=12000 };

static bool fail(struct sv *s,enum sv_fault why)
{
    if(s && s->phase<SV_HOLD) {
        s->phase=SV_HOLD;
        s->fault=why;
        /* Control loss is terminal even before ARM. Revoke pending pool work. */
        if(s->host) (void)nh_health(s->host,s->last.now,0,0,0,NULL,0,false);
    }
    return false;
}

static bool cooling(const struct sv_frame *f)
{
    const unsigned mask=SV_HIGH_PWM|SV_TACH|SV_SENSOR1;
    if((f->flags&mask)!=mask || !f->tach || f->tach>f->now ||
       f->now-f->tach>=MAX_BUDGET || !f->thermal || f->thermal>f->now ||
       f->now-f->thermal>CHECK || f->hold || !f->sensor1 || f->sensor1>=0x1951) return false;
    for(unsigned i=0;i<4;i++)
        if(f->rpm[i]<1000 || ((f->sensor1>>(4*i))&15)>9) return false;
    return true;
}

static bool guard(struct sv *s,const struct sv_frame *f)
{
    const struct sv_frame *p=&s->last;
    if(!f || !f->boot || !f->owner || f->boot!=p->boot || f->owner!=p->owner ||
       (f->flags&SV_GUARDS)!=SV_GUARDS ||
       f->free_kib<(s->phase<=SV_READY ? 9500u : 7500u)) return fail(s,SV_IDENTITY);
    if(f->now<p->now || f->now-p->now>CHECK || !f->watchdog || f->watchdog>f->now ||
       f->watchdog<p->watchdog || f->now-f->watchdog>CHECK) return fail(s,SV_CLOCK);
    if(f->now>=s->end || (s->phase==SV_PAIR && f->now-s->start>=PAIR_LIMIT) ||
       (s->phase>=SV_READY && s->phase<=SV_INIT && f->now-s->second>=ARM_LIMIT) ||
       (s->launch && f->now-s->launch>=START_LIMIT)) return fail(s,SV_DEADLINE);
    if(!cooling(f) || f->tach<p->tach || f->thermal<p->thermal ||
       (f->tach==p->tach && memcmp(f->rpm,p->rpm,sizeof f->rpm)) ||
       (f->thermal==p->thermal && f->sensor1!=p->sensor1)) return fail(s,SV_COOLING);
    return true;
}

bool sv_begin(struct sv *s,struct native_host *h,const struct sv_frame *f,
              uint32_t budget,uint64_t end,uint32_t jobs)
{
    if(!s || s->phase!=SV_EMPTY) return fail(s,SV_BAD_START);
    if(!h || !f) return fail(s,SV_BAD_START);
    *s=(struct sv){.phase=SV_PAIR,.host=h,.last=*f,.start=f->now,.end=end,
                   .budget=budget,.max_jobs=jobs};
    if(!budget || budget>MAX_BUDGET || !jobs || jobs>20 || end<=f->now ||
       end-f->now>60000 || !(f->flags&SV_COLD) || !f->mailbox_idle ||
       !h->serial.session || h->serial.now!=f->now || h->serial.a4 || h->serial.used ||
       h->armed || h->checked || h->host.link.issued || h->count ||
       !nh_read(h,NULL,0,f->now)) return fail(s,SV_BAD_START);
    return guard(s,f);
}

static bool bridge(struct sv *s,const struct sv_frame *f,struct sv_event e)
{
    uint64_t now=f->now;
    if(s->phase!=SV_PAIR && s->phase!=SV_POST && s->phase!=SV_ACTIVE) return false;
    if(e.kind==SV_REQUEST) {
        if(s->pending || !e.clear_verified || e.word!=0xc0018b02u ||
           (s->reply && !e.baseline) || (s->phase==SV_POST && now<=s->arm) ||
           (s->phase!=SV_POST && s->reply && now-s->reply<PAUSE)) return false;
        s->request=now;
        s->baseline=e.baseline;
        s->pending=true;
        return true;
    }
    if(!s->pending || !f->mailbox_idle || now-s->request<SETTLE ||
       (e.word!=0x24040000u && e.word!=0x23040000u)) return false;
    s->pending=false;
    s->reply=now;
    if(s->phase==SV_PAIR) {
        if(!s->first) s->first=now;
        else {
            if(now-s->first<4000 || !s->baseline) return false;
            s->second=now;
            s->phase=SV_READY;
        }
    } else {
        if(f->thermal<=s->arm || !nh_health(s->host,now,s->request,now,
            f->tach,f->rpm,tg_mv(e.word),true)) return false;
        s->phase=SV_ACTIVE;
    }
    return true;
}

bool sv_step(struct sv *s,const struct sv_frame *f,struct sv_event e)
{
    static const uint8_t tx[]={255,85,2,0,164,164,201,188};
    if(!s || s->phase==SV_EMPTY || s->phase>=SV_HOLD) return false;
    if(f && f->now>=s->last.now) s->stop_floor=f->now;
    if(e.kind==SV_STOP) return fail(s,SV_EXTERNAL);
    struct native_host *h=s->host;
    if(h->serial.issued!=h->serial.last_started) {
        if(h->serial.issued-h->serial.last_started!=1) return fail(s,SV_PROTOCOL);
        if(!s->launch) s->launch=h->serial.now;
    }
    if(!guard(s,f)) return false;
    uint64_t now=f->now,seq=s->last.bridge_seq;
    if(e.kind==SV_REQUEST) {
        if(seq==UINT64_MAX) return fail(s,SV_BRIDGE);
        ++seq;
    }
    if(f->bridge_seq!=seq || (!s->pending && e.kind!=SV_REQUEST && !f->mailbox_idle) ||
       (s->pending && now-s->request>=ALARM) ||
       (!s->pending && (s->phase==SV_PAIR || s->phase==SV_ACTIVE) &&
        (s->reply ? now-s->reply>PAUSE+CHECK : now-s->start>CHECK)) ||
       (!s->pending && s->phase==SV_POST && now-s->arm>CHECK)) return fail(s,SV_BRIDGE);
    s->last=*f;
    if(!nh_read(h,NULL,0,now)) return fail(s,SV_NATIVE);
    if(e.kind!=SV_A4_TX && e.kind!=SV_RX && (e.n || e.bytes)) return fail(s,SV_PROTOCOL);
    switch(e.kind) {
    case SV_TICK: break;
    case SV_REQUEST: case SV_REPLY:
        if(!bridge(s,f,e)) return fail(s,SV_BRIDGE);
        break;
    case SV_A4_TX:
        if(s->phase!=SV_READY || !(f->flags&SV_UART_EMPTY) || now<=s->second ||
           !e.bytes || e.n!=8 || memcmp(tx,e.bytes,8)) return fail(s,SV_PROTOCOL);
        s->phase=SV_A4;
        break;
    case SV_RX:
        if((s->phase!=SV_A4 && s->phase!=SV_ACTIVE && s->phase!=SV_POST) || !e.bytes || !e.n ||
           (s->phase==SV_A4 && e.n>8u-h->serial.used) ||
           (s->phase==SV_POST && !tg_post_input(&h->serial,e.bytes,e.n)) ||
           !nh_read(h,e.bytes,e.n,now)) return fail(s,SV_PROTOCOL);
        if(s->phase==SV_A4 && h->serial.a4) s->phase=SV_INIT;
        break;
    case SV_WITNESS:
        if(s->phase!=SV_INIT) return fail(s,SV_PROTOCOL);
        if(e.word!=0x4dc10001) {
            /* Reads can skip intermediate markers. Never accept a regression
             * or extend the quiet interval on progress. */
            unsigned rank=e.word==0x5f3eb671 ? 1 : e.word==0x4db5e101 ? 2 :
                          e.word==0x4db5e102 ? 3 : 0;
            if(!rank || rank<s->progress) return fail(s,SV_PROTOCOL);
            s->progress=rank;
            break;
        }
        if(!nh_arm(h,e.word,now,s->end,s->max_jobs,s->budget))
            return fail(s,SV_PROTOCOL);
        s->arm=now;
        s->phase=SV_POST;
        break;
    default: return fail(s,SV_PROTOCOL);
    }
    if(h->serial.issued==h->serial.last_started) s->launch=0;
    return true;
}

bool sv_allow(struct sv *s,const struct sv_frame *f)
{
    return sv_step(s,f,(struct sv_event){.kind=SV_TICK}) &&
        s->phase==SV_ACTIVE && s->host->checked;
}

bool sv_retire(struct sv *s,const struct sv_frame *f)
{
    unsigned mask=SV_REAPED|SV_QUIET|SV_PHYSICAL_STOP|SV_RECOVERY|
                  SV_COOLED_THROUGH_STOP|SV_ARCHIVED;
    if(!s || s->phase!=SV_HOLD || !f || f->boot!=s->last.boot || f->owner!=s->last.owner ||
       f->now<=s->last.now || f->now<=s->stop_floor || f->tach<=s->stop_floor ||
       f->thermal<=s->stop_floor || !cooling(f) || (f->flags&mask)!=mask || !f->mailbox_idle)
        return false;
    s->phase=SV_RETIRED;
    return true;
}
