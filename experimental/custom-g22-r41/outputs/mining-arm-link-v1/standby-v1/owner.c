#define _GNU_SOURCE
#include "owner.h"
#include "transfer.h"
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string.h>
#include <sys/random.h>

/* Version 1, little endian. Sequence, epoch, transition and monotonic ms.
 * Only a verified STANDBY receipt can close an active episode. */
enum { OPENED=1, RUN_REQUEST, RESTART_REQUEST, STOP_REQUEST, SAFE, FAILED, PROVISIONED, RESERVED };
enum { SIZE=44, LIMIT=32768 };
static void put(unsigned char *b,uint64_t n) {
    for (int i=0;i<8;i++,n>>=8) b[i]=(unsigned char)n;
}
static uint64_t get(const unsigned char *b) {
    uint64_t n=0;
    for (int i=7;i>=0;i--) n=(n<<8)|b[i];
    return n;
}
static uint32_t checksum(const unsigned char *b) {
    uint32_t c=~0u;
    for (int i=0;i<SIZE-4;i++) {
        c^=b[i];
        for (int bit=0;bit<8;bit++) c=(c>>1)^((c&1)?0xedb88320u:0);
    }
    return ~c;
}
static bool identity(const struct owner *o) {
    struct stat a,b;
    if (o->marker<0) return !o->power.epoch; /* provisioning and recovery */
    return !fstat(o->dir,&a) && !lstat(o->path,&b) && a.st_ino==b.st_ino &&
        a.st_dev==b.st_dev && (a.st_mode&0777)==0700 && a.st_uid==geteuid() &&
        !fstat(o->marker,&a) && !fstatat(o->dir,"in-use",&b,AT_SYMLINK_NOFOLLOW) &&
        a.st_ino==b.st_ino && a.st_dev==b.st_dev && a.st_nlink==1 && a.st_size==0;
}
static bool fresh(struct owner *o) {
    uint64_t now=o->clock_ms(o->context);
    if (now<o->power.last || (o->power.valid_until && now>=o->power.valid_until) ||
        (o->power.deadline && now>=o->power.deadline)) return false;
    o->power.last=now;
    return true;
}
static bool attached(const struct owner *o) {
    struct stat a,b;
    return identity(o) && !fstat(o->file,&a) && a.st_nlink==1 && S_ISREG(a.st_mode) &&
        a.st_uid==geteuid() && (a.st_mode&0777)==0600 &&
        a.st_size==(off_t)(o->sequence*SIZE) &&
        !fstatat(o->dir,"intent",&b,AT_SYMLINK_NOFOLLOW) &&
        a.st_ino==b.st_ino && a.st_dev==b.st_dev;
}
static bool record(struct owner *o,unsigned event) {
    unsigned char b[SIZE]={'G','1','P',1,event,o->power.state,o->power.fault,0};
    put(b+8,o->sequence+1); put(b+16,o->power.epoch);
    /* RESERVED packs session above the low 32 transition bits. */
    uint64_t transition=o->power.transition;
    if (event==RESERVED) {
        if (transition>UINT32_MAX || !o->reserved_session) return false;
        transition|=(uint64_t)o->reserved_session<<32;
    }
    put(b+24,transition); put(b+32,o->power.last);
    uint32_t c=checksum(b);
    for (int i=0;i<4;i++) b[40+i]=(unsigned char)(c>>(8*i));
    if (o->sequence>=LIMIT || !attached(o) ||
        write(o->file,b,SIZE)!=SIZE || fsync(o->file) || fsync(o->dir)) return false;
    ++o->sequence;
    return attached(o);
}
static bool parse_intent(struct owner *o,struct start_snapshot *start) {
    struct stat st;
    if (fstat(o->file,&st) || st.st_size<=0 || st.st_size%SIZE ||
        st.st_size>SIZE*LIMIT) return false;
    o->sequence=st.st_size/SIZE;
    if (!attached(o)) return false;
    unsigned char b[SIZE];
    uint64_t epoch=0,phase=0,stamp=0;
    unsigned last=0;
    uint32_t high=0;
    for (uint64_t i=1;i<=o->sequence;i++) {
        if (read(o->file,b,SIZE)!=SIZE || memcmp(b,"G1P\1",4) ||
            get(b+8)!=i || !get(b+24) || b[6] || b[7]) return false;
        uint32_t c=checksum(b);
        for (int j=0;j<4;j++) if (b[40+j]!=(unsigned char)(c>>(8*j))) return false;
        if (b[4]==OPENED) {
            if (last!=SAFE && last!=PROVISIONED) return false;
            if (get(b+24)!=1 || get(b+16)==epoch) return false;
            epoch=get(b+16); phase=stamp=0;
        }
        if (i==1 && b[4]==PROVISIONED && b[5]==UNKNOWN && !get(b+16)) {
            last=PROVISIONED; continue;
        }
        if (!epoch || get(b+16)!=epoch) return false;
        uint64_t transition=get(b+24);
        if (b[4]==RESERVED) {
            uint32_t session=transition>>32;
            transition=(uint32_t)transition;
            if (!transition || transition<=phase || session<=high || session==8421221u ||
                b[5]!=INITIALIZING || (last!=RUN_REQUEST && last!=RESTART_REQUEST)) return false;
            high=session;
        }
        if (start && i==o->sequence) {
            bool run=b[4]==RUN_REQUEST && last==SAFE && phase!=UINT64_MAX && transition==phase+1;
            bool restart=b[4]==RESTART_REQUEST && last==RESERVED && phase<=UINT64_MAX-3 && transition==phase+3;
            if (!run && !restart) return false;
        }
        if (transition<phase || get(b+32)<stamp) return false;
        phase=transition; stamp=get(b+32);
        switch (b[4]) {
        case RESERVED: break;
        case OPENED: case RESTART_REQUEST: if (b[5]!=STOPPING) return false; break;
        case RUN_REQUEST: if (b[5]!=SPINUP || last!=SAFE) return false; break;
        case STOP_REQUEST: if (b[5]!=STOPPING && b[5]!=RUNDOWN && b[5]!=STANDBY) return false; break;
        case SAFE: if (b[5]!=STANDBY) return false; break;
        default: return false;
        }
        last=b[4];
    }
    if (high<o->highest_session) return false;
    o->highest_session=high;
    if (start) {
        if ((last!=RUN_REQUEST && last!=RESTART_REQUEST) || !epoch) return false;
        *start=(struct start_snapshot){.epoch=epoch,.transition=phase,.sequence=o->sequence,.record_ms=stamp,.highest=high,.restart=last==RESTART_REQUEST};
        return true;
    }
    return last==SAFE || last==PROVISIONED;
}
static bool recover(struct owner *o) { return parse_intent(o,NULL); }

static bool inspect_start(int dir,const char *path,struct start_snapshot *out,
                          const struct start_snapshot *expected) {
    struct owner view={.dir=dir};
    if (dir<0 || !path || *path!='/' || strlen(path)>=sizeof view.path) return false;
    strcpy(view.path,path);
    const int flags=O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW;
    view.marker=openat(dir,"in-use",flags);
    if (view.marker<0) return false;
    view.file=openat(dir,"intent",flags);
    struct stat marker,file;
    struct start_snapshot snap={0};
    bool ok=view.file>=0 && !fstat(view.marker,&marker) && S_ISREG(marker.st_mode) &&
        marker.st_uid==geteuid() && (marker.st_mode&0777)==0600 &&
        !fstat(view.file,&file) && marker.st_dev==file.st_dev && marker.st_ino!=file.st_ino;
    if (ok && expected) {
        view.sequence=expected->sequence;
        ok=expected->epoch && expected->transition && view.sequence && view.sequence<=LIMIT &&
            expected->filesystem==file.st_dev && expected->intent==file.st_ino &&
            expected->marker==marker.st_ino;
        unsigned char tail[SIZE];
        if (ok) ok=pread(view.file,tail,SIZE,(off_t)((view.sequence-1)*SIZE))==SIZE &&
            !memcmp(tail,"G1P\1",4) && !tail[6] && !tail[7] &&
            tail[4]==(expected->restart?RESTART_REQUEST:RUN_REQUEST) &&
            tail[5]==(expected->restart?STOPPING:SPINUP) &&
            get(tail+8)==view.sequence && get(tail+16)==expected->epoch &&
            get(tail+24)==expected->transition && get(tail+32)==expected->record_ms;
        if (ok) {
            uint32_t crc=checksum(tail);
            for (int j=0;j<4;j++) if (tail[40+j]!=(unsigned char)(crc>>(8*j))) ok=false;
        }
    } else if (ok) {
        ok=parse_intent(&view,&snap);
        snap.filesystem=file.st_dev;
        snap.intent=file.st_ino;
        snap.marker=marker.st_ino;
    }
    ok=ok && attached(&view);
    if (view.file>=0 && close(view.file)) ok=false;
    if (close(view.marker)) ok=false;
    if (ok && out) *out=snap;
    return ok;
}
bool owner_start_snapshot(int dir,const char *path,struct start_snapshot *out) {
    return out && inspect_start(dir,path,out,NULL);
}
bool owner_start_current(int dir,const char *path,const struct start_snapshot *start) {
    return start && inspect_start(dir,path,NULL,start);
}
static bool owns(const struct owner *o) {
    return o->pid==getpid() && o->dir>=0 && o->file>=0;
}
static void emergency(struct owner *o) {
    if (o->protection.trip_and_cool && !o->tripped) {
        o->tripped=true;
        o->protection.trip_and_cool(o->protection.ctx);
    }
}
static bool request_stop(struct owner *o,const struct power *p,uint32_t session) {
    if (!o->protection.stop_and_cool || p->state!=STOPPING) return true;
    if (o->stop.transition==p->transition) return !o->tripped;
    o->stop=(struct stop_ticket){p->epoch,p->transition,p->deadline,session};
    bool sent=o->protection.stop_and_cool(o->protection.ctx,&o->stop);
    o->last_idle=0;
    o->stop_sent=o->clock_ms(o->context);
    if (sent && o->stop_sent>=p->last && o->stop_sent<p->deadline) return true;
    emergency(o);
    return false;
}
static void revoke_work(struct owner *o) {
    uint32_t session=o->mcu_session?o->mcu_session:o->reserved_session;
    if (!session && o->transfer && o->transfer->owner==o && o->transfer->epoch==o->power.epoch)
        session=o->transfer->session;
    o->reserved_session=0;
    o->reserved_ledger=NULL;
    o->transfer=NULL;
    o->reactor=NULL;
    o->mcu_session=o->last_started_job=0;
    if (o->power.state==FAULT) emergency(o);
    else if (!request_stop(o,&o->power,session)) {
        o->power.state=FAULT;
        o->power.fault=TRIP;
        o->power.restart=false;
    }
    if (o->pending) o->cancel_pending(o->pending);
    o->revoke(o->context);
}
static void latch(struct owner *o) {
    if (o->power.state!=FAULT) o->power.fault=TRIP;
    o->power.state=FAULT;
    revoke_work(o);
    o->power.restart=false;
    (void)record(o,FAILED);
}
void owner_trip(struct owner *o) {
    if (o && owns(o) && o->power.state!=FAULT) latch(o);
}
void owner_pool_failed(struct owner *o) {
    if (!owns(o) || o->power.state==FAULT) return;
    o->power.fault=POOL_FAILURE;
    o->power.state=FAULT;
    latch(o);
}
/* A separate in-use marker survives an interrupted owner even if the
 * journal is truncated back to a clean prefix. Never auto-repair it. */
bool owner_bind(struct owner *o,const char *stage,const struct bytes approved[PARTS]) {
    if (!owns(o) || o->bound || o->power.observed || o->power.state!=STOPPING) return false;
    o->bound=bundle_capture(stage,approved);
    return o->bound!=NULL;
}
static bool same_reference(struct bytes a,struct bytes b) {
    return a.data && b.data && a.size && a.size==b.size && !memcmp(a.data,b.data,a.size);
}
bool owner_session_allowed(uint32_t id,uint32_t highest) {
#ifdef G1_RESTART_PIN
    if (!restart_tag(id)) return false;
#endif
    return id>highest && id!=8421221u;
}
bool owner_reserve(struct owner *o,uint64_t epoch,uint64_t transition,const struct session_image *ref) {
    if (!ref) return false;
    uint32_t session=ref->id;
    if (!o || !owns(o) || !o->bound || !o->reviewed ||
        !owner_session_allowed(session,o->highest_session) || o->reserved_transition>=transition ||
        o->delivered==transition || o->power.epoch!=epoch || o->power.transition!=transition ||
        o->power.state!=INITIALIZING || o->power.observed<=o->power.entered) return false;
    if (!same_reference(bundle_get(o->bound,APP),ref->app) ||
        !same_reference(bundle_get(o->bound,APP_MAP),ref->map)) return false;
    o->reserved_session=session;
    o->reserved_transition=transition;
    if (!fresh(o) || !record(o,RESERVED) || !fresh(o)) {
        latch(o);
        return false;
    }
    o->highest_session=session;
    return true;
}
bool owner_deliver(struct owner *o,uint64_t epoch,uint64_t transition,consume_fn fn,void *ctx) {
    struct power *p=&o->power;
    if (!owns(o) || !fn || epoch!=p->epoch || transition!=p->transition ||
        o->delivered==transition || p->observed<=p->entered ||
        (p->state!=INITIALIZING && p->state!=CONNECTING)) return false;
    if (!attached(o) || !bundle_matches(o->bound) || !fresh(o)) {
        latch(o);
        return false;
    }
    if (p->state==INITIALIZING && (!o->reviewed || o->reserved_transition!=transition ||
        !o->reserved_session || o->reserved_session!=o->highest_session)) return false;
    if (!fn(ctx,o->bound,epoch,transition,p->state) || !fresh(o)) {
        latch(o);
        return false;
    }
    o->delivered=transition;
    return true;
}
bool owner_finish(struct owner *o) {
    if (!owns(o) || o->custody || o->pending || o->settlement_failed || o->power.state!=STANDBY || o->power.restart ||
        o->power.observed<=o->power.entered) return false;
    revoke_work(o);
    bool ok=attached(o) && lseek(o->file,0,SEEK_SET)==0 && recover(o) &&
        attached(o) && fresh(o) && !unlinkat(o->dir,"in-use",0) && !fsync(o->dir);
    owner_close(o);
    return ok;
}
bool owner_close(struct owner *o) {
    if (owns(o)) {
        if (o->power.state!=STANDBY) emergency(o);
        revoke_work(o);
    }
    if (o->pending) {
        if (!owns(o)) return false;
        (void)o->collect_pending(o->pending);
        if (o->pending) return false;
    }
    /* The transfer can still borrow bundle bytes after work revocation.
     * Preserve the lock, marker and borrowed storage on uncertain teardown. */
    if (o->custody) return false;
    bundle_free(o->bound);
    o->bound=NULL;
    o->session_ledger=NULL;
    if (o->marker>=0) close(o->marker);
    if (o->file>=0) close(o->file);
    if (o->dir>=0) close(o->dir);
    o->marker=o->file=o->dir=-1;
    return true;
}
bool owner_provision(const char *path) {
    struct owner o={.file=-1,.marker=-1,.power.transition=1};
    struct stat st;
    o.dir=open(path,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if (o.dir<0) return false;
    if (!fstat(o.dir,&st) && st.st_uid==geteuid() && (st.st_mode&0777)==0700 &&
        !flock(o.dir,LOCK_EX|LOCK_NB))
        o.file=openat(o.dir,"intent",O_CREAT|O_EXCL|O_APPEND|O_WRONLY|O_CLOEXEC,0600);
    bool ok=o.file>=0 && record(&o,PROVISIONED);
    owner_close(&o);
    return ok;
}
static bool open_owner(struct owner *o,const char *path,uint64_t now,
                void (*revoke)(void *),uint64_t (*clock_ms)(void *),void *context,
                struct stop_channel channel) {
    struct stat st;
    *o=(struct owner){.dir=-1,.file=-1,.marker=-1,.clock_ms=clock_ms,.pid=getpid(),.revoke=revoke,.context=context};
    if (!revoke || !clock_ms || !path || path[0]!='/' || strlen(path)>=sizeof o->path) return false;
    strcpy(o->path,path);
    o->dir=open(path,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if (o->dir<0 || fstat(o->dir,&st) || st.st_uid!=geteuid() ||
        (st.st_mode&0777)!=0700 || flock(o->dir,LOCK_EX|LOCK_NB)) goto bad;
    o->protection=channel;
    uint64_t epoch;
    if (getrandom(&epoch,sizeof epoch,GRND_NONBLOCK)!=sizeof epoch || !epoch) {
        emergency(o);
        goto bad;
    }
    struct power opening;
    power_init(&opening,epoch,now);
    if (opening.state!=STOPPING || !request_stop(o,&opening,0)) {
        emergency(o);
        goto bad;
    }
    revoke(context);
    int flags=O_RDWR|O_CLOEXEC|O_APPEND|O_NOFOLLOW|O_NONBLOCK;
    o->file=openat(o->dir,"intent",flags);
    if (o->file<0 || !recover(o)) goto bad;
    o->marker=openat(o->dir,"in-use",O_WRONLY|O_CLOEXEC|O_CREAT|O_EXCL,0600);
    if (o->marker<0 || fsync(o->dir)) goto bad;
    o->power=opening;
    if (o->power.state!=STOPPING || !record(o,OPENED) || !fresh(o)) goto bad;
    return true;
bad:
    emergency(o);
    owner_close(o);
    return false;
}
bool owner_open(struct owner *o,const char *path,uint64_t now,
                void (*revoke)(void *),uint64_t (*clock_ms)(void *),void *context) {
    return open_owner(o,path,now,revoke,clock_ms,context,(struct stop_channel){0});
}
bool owner_open_protected(struct owner *o,const char *path,uint64_t now,
                void (*revoke)(void *),uint64_t (*clock_ms)(void *),void *context,
                struct stop_channel channel) {
    return channel.stop_and_cool && channel.trip_and_cool && channel.observe &&
        open_owner(o,path,now,revoke,clock_ms,context,channel);
}
bool owner_request(struct owner *o,uint64_t epoch,uint64_t transition,
                   enum intent op,uint64_t now,uint64_t start_by) {
    if (!owns(o) || o->power.state==FAULT) return false;
    if (op==START && (o->pending || o->custody)) return false;
    if ((op==START || op==RESTART) && (o->settlement_failed || !o->bound ||
        (o->reviewed && o->power.observed<=o->power.entered))) return false;
    if (!power_request(&o->power,epoch,transition,op,now,start_by)) {
        if (o->power.state==FAULT) latch(o);
        return false;
    }
    if (op!=START) revoke_work(o);
    if (o->power.state==FAULT) {
        (void)record(o,FAILED);
        return false;
    }
    if ((op==START || op==RESTART) && !bundle_matches(o->bound)) {
        latch(o);
        return false;
    }
    unsigned event=op==START?RUN_REQUEST:op==RESTART?RESTART_REQUEST:
        o->power.state==STANDBY?SAFE:STOP_REQUEST;
    if (record(o,event) && fresh(o)) return true;
    latch(o);
    return false;
}
bool owner_work_ready(struct owner *o,uint64_t epoch,uint64_t connecting) {
    if (!o || !owns(o) || !o->bound || o->power.state!=MINING ||
        o->power.epoch!=epoch || !connecting || connecting==UINT64_MAX ||
        o->delivered!=connecting || o->power.transition!=connecting+1 ||
        o->power.observed<=o->power.entered || !o->power.valid_until) return false;
    if (attached(o) && fresh(o)) return true;
    latch(o);
    return false;
}
struct demand owner_tick(struct owner *o,const struct sample *s,uint64_t now) {
    if (owns(o) && o->power.state!=FAULT) {
        enum phase before=o->power.state;
        if (s && ((before==INITIALIZING && s->initialized) ||
                  (before==CONNECTING && s->pool_ready)) &&
            o->delivered!=o->power.transition) {
            latch(o);
            goto trip;
        }
        struct sample guarded;
        if (s) {
            guarded=*s;
            s=&guarded;
            if ((o->pending || o->settlement_failed) && (before==STOPPING || before==RUNDOWN))
                guarded.submissions_settled=false;
            if (o->protection.observe && (before==STOPPING || before==RUNDOWN ||
                                         before==STANDBY || before==SPINUP)) {
                struct idle_receipt r={0};
                if (o->tripped || !o->protection.observe(o->protection.ctx,&r)) {
                    latch(o);
                    goto trip;
                }
                uint64_t completed=o->clock_ms(o->context);
                if (completed<now || s->observed>now ||
                    (o->last_idle && r.first>o->last_idle) ||
                    r.ticket.epoch!=o->stop.epoch || r.ticket.transition!=o->stop.transition ||
                    r.ticket.session!=o->stop.session || r.ticket.deadline!=o->stop.deadline ||
                    r.first<=o->stop_sent || r.first>r.observed || r.observed<=o->last_idle ||
                    r.observed>s->observed || completed>=r.valid_until || !r.continuous ||
                    !sample_window_valid(r.observed,r.valid_until) ||
                    !sample_window_valid(s->observed,s->valid_until)) {
                    latch(o);
                    goto trip;
                }
                now=completed;
                o->last_idle=r.observed;
                if (r.valid_until<guarded.valid_until) guarded.valid_until=r.valid_until;
                guarded.execution_idle &= r.load_low;
                guarded.rail_state_safe &= r.rails_safe;
                guarded.rundown_complete &= r.cooled;
            }
        }
        struct demand d=power_tick(&o->power,s,now);
        if (before==RUNDOWN && !d.emergency_trip && o->custody &&
            (o->power.state==STANDBY || o->power.state==SPINUP)) {
            /* No SAFE record, reuse or clean exit on ambiguous retirement. */
            if (!fresh(o) || !o->retire || !o->retire(o->custody,o) || !fresh(o)) {
                latch(o);
                goto trip;
            }
            o->custody=NULL;
            o->retire=NULL;
        }
        /* Guard both initial entry and restart after the entire rundown.
         * Only the private snapshot may be consumed after this check. */
        bool activating=(before==SPINUP && o->power.state==INITIALIZING) ||
            (before==INITIALIZING && o->power.state==CONNECTING);
        if (!d.emergency_trip && (!activating || bundle_matches(o->bound)) && attached(o) &&
            (before==STANDBY || o->power.state!=STANDBY || record(o,SAFE)) && fresh(o)) return d;
        latch(o);
    }
trip:
    return (struct demand){.emergency_trip=true,.close_work=true,
        .maximum_fans=true,.stop_compute=true};
}
