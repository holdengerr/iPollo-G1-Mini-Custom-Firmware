#define _GNU_SOURCE
#include "engine.h"
#include "sd_feedback.h"
#include "images.h"
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>
#include <time.h>

#define STATE "/var/lib/g1-native"
#define RUNS STATE "/runs"
#define JOURNAL STATE "/journal"
#define APPROVAL "/etc/g1m/approval"
#define READ_FLAGS (O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK)


/* One cold invocation. No automatic provisioning, reuse after abort, or
 * command-line injection of hardware attestations. */
static struct {
    struct sd_feedback feedback;
    char uuid[37],ledger[160];
    unsigned char profile[65536];
    uint64_t publication,epoch;
    struct g1_tach worker_tach;
    bool entered;
} local;

static int directory(const char *path,bool persistent) {
    int fd=open(path,READ_FLAGS|O_DIRECTORY);
    struct stat s;
    struct statfs fs;
    struct statvfs v;
    if (fd>=3 && !fstat(fd,&s) && !s.st_uid && (s.st_mode&07777)==0700 &&
        (!persistent || (!fstatfs(fd,&fs) && fs.f_type!=TMPFS_MAGIC &&
        (unsigned long)fs.f_type!=RAMFS_MAGIC && !fstatvfs(fd,&v) && !(v.f_flag&ST_RDONLY)))) return fd;
    if (fd>=0) close(fd);
    return -1;
}

static bool boot_identity(struct parent_health *p) {
    char raw[38];
    int fd=open("/proc/sys/kernel/random/boot_id",READ_FLAGS);
    if (fd<0) return false;
    ssize_t n=read(fd,raw,sizeof raw);
    if (close(fd) || n!=37 || raw[36]!='\n') return false;
    memcpy(local.uuid,raw,36);
    if (!sd_same_boot(local.uuid)) return false;
    uint64_t ref=1469598103934665603ULL;
    for (unsigned i=0;i<36;i++) ref=(ref^(unsigned char)raw[i])*1099511628211ULL;
    p->boot=p->tach.boot=ref;
    return !!ref;
}

/* Locate a single candidate. The existing tach reader independently
 * validates its full argv, PID, birth, parent and output on every poll. */
static bool tach_identity(struct g1_tach *t) {
    DIR *proc=opendir("/proc");
    if (!proc) return false;
    bool ok=true;
    for (;;) {
        errno=0;
        struct dirent *ent=readdir(proc);
        if (!ent) { ok=!errno; break; }
        char *end;
        unsigned long pid=strtoul(ent->d_name,&end,10);
        if (*end || pid<2 || pid>INT_MAX) continue;
        char path[64],buf[1024];
        snprintf(path,sizeof path,"/proc/%lu/exe",pid);
        ssize_t n=readlink(path,buf,sizeof buf);
        static const char exe[]="/usr/bin/custom-fantach";
        if (n!=(ssize_t)sizeof exe-1 || memcmp(buf,exe,sizeof exe-1)) continue;
        if (t->pid) { ok=false; break; }
        snprintf(path,sizeof path,"/proc/%lu/stat",pid);
        int fd=open(path,READ_FLAGS);
        if (fd<0) { ok=false; break; }
        n=read(fd,buf,sizeof buf-1);
        if (close(fd) || n<1 || n>=(ssize_t)sizeof buf-1) { ok=false; break; }
        buf[n]=0;
        char *field=strrchr(buf,')');
        if (!field || field[1]!=' ') { ok=false; break; }
        field+=2;
        for (unsigned i=3;field && i<22;i++) {
            field=strchr(field,' ');
            if (field) ++field;
        }
        if (!field) { ok=false; break; }
        errno=0;
        t->birth=strtoull(field,&end,10);
        if (errno || *end!=' ' || !t->birth) { ok=false; break; }
        t->pid=(uint32_t)pid;
    }
    if (closedir(proc) || !ok || !t->pid) return false;
    /* Reject replacement between the power hook and the first scan. */
    char expected[64],actual[64];
    int n=snprintf(expected,sizeof expected,"%u %" PRIu64 "\n",t->pid,t->birth);
    int fd=open("/var/run/g1-native/tach.pid",READ_FLAGS);
    if (fd<0) return false;
    struct stat st;
    bool match=n>0 && (size_t)n<sizeof expected && !fstat(fd,&st) &&
        S_ISREG(st.st_mode) && !st.st_uid && st.st_nlink==1 &&
        (st.st_mode&07777)==0600 && st.st_size==n &&
        read(fd,actual,sizeof actual)==n && !memcmp(expected,actual,n);
    return !close(fd) && match;
}

static bool identity(struct engine *e) {
    struct linked_parent *p=&e->parent;
    struct stat tty,host,image;
    if (lstat("/dev/ttyS1",&tty) || !S_ISCHR(tty.st_mode) || tty.st_uid ||
        tty.st_rdev!=makedev(4,65) || !tty.st_ino || !tty.st_dev) return false;
    p->source.tty_fs=tty.st_dev;
    p->source.tty_ino=tty.st_ino;
    p->source.executable=open("/usr/bin/g1-engine",READ_FLAGS);
    return p->source.executable>=3 && !fstat(p->source.executable,&host) &&
        S_ISREG(host.st_mode) && host.st_size>0 && host.st_size<=1024*1024 &&
        !host.st_uid && !(host.st_mode&0022) && !stat("/proc/self/exe",&image) &&
        host.st_dev==image.st_dev && host.st_ino==image.st_ino &&
        boot_identity(&p->health) && tach_identity(&p->health.tach);
}

#include "session.inc"

/* The independently issued session number is consumed once. Use an
 * exclusive persistent reservation even across reboots and empty ledgers.
 * The journal separately rejects IDs below its previous high-water mark. */
static bool reserve(struct engine *e) {
    int dir=directory(RUNS,true);
    if (dir<0) return false;
    uint32_t id=e->device.image.id;
    bool ok=consume_session(dir,id,local.uuid);
    if (close(dir) || !ok) return false;
    int n=snprintf(local.ledger,sizeof local.ledger,RUNS "/%s.%08" PRIx32 ".ledger",local.uuid,id);
    if (n<=0 || (size_t)n>=sizeof local.ledger) return false;
    e->ledger_path=local.ledger;
    return true;
}

/* Neither the profile proposal nor live staging supplies the approval.
 * Owner rechecks file identity, host, pool, profile and binary bytes at
 * admission. The G22 and loader bytes come only from linked review pins. */
static bool pins(struct engine *e) {
    if (!restart_reference_pins(e->approved)) return false;
    int dir=directory(APPROVAL,false);
    if (dir<0) return false;
    int fd=openat(dir,"profile.approved",READ_FLAGS);
    struct stat st,after;
    bool ok=!close(dir) && fd>=3 && !fstat(fd,&st) && S_ISREG(st.st_mode) &&
        !st.st_uid && st.st_nlink==1 && (st.st_mode&07777)==0400 &&
        st.st_size>0 && (size_t)st.st_size<=sizeof local.profile &&
        read(fd,local.profile,sizeof local.profile)==st.st_size &&
        !fstat(fd,&after) && after.st_size==st.st_size &&
        after.st_ctim.tv_sec==st.st_ctim.tv_sec && after.st_ctim.tv_nsec==st.st_ctim.tv_nsec;
    if (fd>=0 && close(fd)) ok=false;
    if (!ok) return false;
    e->approved[PROFILE]=(struct bytes){local.profile,(size_t)st.st_size};
    e->device.image.app=e->approved[APP];
    e->device.image.map=e->approved[APP_MAP];
    e->stage=STATE "/stage";
    e->approval=APPROVAL;
    e->proposals="/etc/g1m/proposals";
    e->parent.journal_path=JOURNAL;
    e->parent.journal_dir=directory(JOURNAL,true);
    return e->parent.journal_dir>=3;
}

static bool prime(struct engine *e,const struct sd_issue_pin *prior) {
    struct parent_health *h=&e->parent.health;
    struct worker_link *link=&e->mining.link;
    struct sd_feedback *s=&local.feedback;
    if (prior && memcmp(local.uuid,prior->boot_uuid,sizeof local.uuid)) return false;
    enum g1_tach_result result=prior?sd_resume_start(h,s,link,prior):
        sd_fresh_start(h,s,link,local.uuid);
    while (result==GT_PRIMING) {
        uint64_t lease=e->protect(&e->parent);
        struct timespec now;
        if (!lease || clock_gettime(CLOCK_MONOTONIC,&now) || now.tv_sec<0) return false;
        uint64_t ns=(uint64_t)now.tv_sec*1000000000ULL+now.tv_nsec;
        if (ns>=lease || ns>=e->end_ns) return false;
        result=sd_parent_prime(h,s,link);
    }
    return result==GT_READY && sd_issue_unchanged(s);
}


/* Capability inventory for the compiled image. These are independent of
 * the local device checks. The installed g1power guard supplies neither
 * the MCU clock witness nor a short-deadline trip on custom image loss. */
static bool capabilities(const struct engine *e,bool report) {
    bool ok=true;
#define NEED(test,text) do { if (!e || !(test)) { ok=false; if (report) fputs("missing: " text "\n",stderr); } } while (0)
    NEED(e->slot.init.witness && e->device.source && e->parent.health.read,
        "G22 independent clock/stall witness, fresh custom thermal and watchdog evidence");
    NEED(e->protect && e->parent.watch.protect && e->parent.watch.trip &&
         e->stop.stop_and_cool && e->stop.observe && e->stop.trip_and_cool,
        "independent trip, cooldown, measured load and safe rail observations");
    NEED(e->parent.source.external.valid && e->parent.released && e->mining.native.valid &&
         e->device.rail_guard && e->device.command_grant,
        "continuous console and bus exclusion, guard coexistence and first-writer grant");
    NEED(e->device.send && e->device.continuity && e->device.released && e->mining.native.recover,
        "qualified loader transport, reset continuity, release and partial-load recovery");
    NEED(e->passive_worker && e->passive_lease,
        "post-release observation without UART or bus access");
    NEED(e->sample && e->revoke && e->device.record && e->slot.init.tach &&
         e->parent.health.owner && e->parent.health.reference,
        "board sample, revocation, trace and worker tach binding");
    NEED(restart_tag(e->device.image.id), "unused durable session tag");
    NEED(e->device.generation && e->device.start_budget_ms &&
         e->device.receipt_end_ns && e->device.trial_end_ms && e->end_ns,
        "reset generation and approved operating window");
#undef NEED
    return ok;
}

#include "trace.inc"
static void board_revoke(void *ctx) {
    struct engine *e=ctx;
    if (!e || e->owner.pid!=getpid()) return;
    /* Stop admission synchronously even if the durable writer is busy.
     * A later ledger completion cannot make a revoked job current. */
    e->host.host.height=0;
    if (e->host.pool.pool) gp_disconnect(&e->host.pool);
    if (e->device.ledger) pl_revoke(e->device.ledger);
}
static bool tach_publication(void *ctx,uint64_t *epoch,uint64_t *at) {
    (void)ctx;
    struct g1_tach *t=&local.worker_tach;
    if (!epoch || !at || g1_tach_poll(t)!=GT_READY) return false;
    if (t->epoch!=local.epoch) {
        local.epoch=t->epoch;
        local.publication=t->checked;
    }
    *epoch=local.epoch;
    *at=local.publication;
    return *epoch && *at;
}
/* This is the child's private copy after fork. Parent polling cannot
 * advance it. Keep it primed during loader transfer and SV_PAIR, before
 * the first SV_READY call. The startup callback still polls directly
 * around the write and only a new publication can advance its receipt. */
bool board_startup_tach(uint64_t now_ns) {
    struct g1_tach *t=&local.worker_tach;
    uint64_t ms=now_ns/1000000u,epoch,receipt;
    if (!local.entered || t->failed || !t->checked || !t->floor ||
        !t->epoch || t->epoch!=local.epoch || ms<t->checked) return false;
    if (ms-t->checked<100) return true;
    return tach_publication(NULL,&epoch,&receipt);
}

static int check(struct engine *e) {
    if (!e) return 78;
    e->device.record=record_observation;
    e->device.record_ctx=e;
    e->context=e;
    e->revoke=board_revoke;
    e->slot.init.tach=tach_publication;
    e->parent.watch.observe=parent_health_observe;
    struct bytes refs[PARTS]={0};
    static const unsigned char parked[]={0x13,0x05,0x00,0x00,0x67,0x80,0x00,0x00};
    const size_t clock_offset=0xd000u+0x3c80u;
    if (!restart_reference_pins(refs) || !refs[APP].data ||
        refs[APP].size<clock_offset+sizeof parked) {
        fputs("missing: compiled G22 restart image pins\n",stderr);
        return 78;
    }
    bool blocked=!memcmp(refs[APP].data+clock_offset,parked,sizeof parked);
    if (blocked) fputs("G22 review pin refuses clock startup before peripheral initialization\n",stderr);
    /* No state access for parked review images. This read-only selection
     * cannot grant hardware ownership, a reset generation or a lease. */
    if (!blocked && !e->device.image.id) {
        int dir=directory(RUNS,true);
        if (dir>=0) {
            uint32_t id;
            bool ok=next_session(dir,&id);
            if (!close(dir) && ok) e->device.image.id=id;
        }
    }
    /* No approved physical provider is linked in this review package.
     * Report all required ports, never promote a different pin on its own. */
    return capabilities(e,true) && !blocked ? 0 : 78;
}

static bool prepare(struct engine *e) {
    if (!e || local.entered || geteuid()!=0 || getegid()!=0 || !capabilities(e,true)) return false;
    local.entered=true;
    struct rlimit zero={0,0};
    if (setrlimit(RLIMIT_CORE,&zero) || !identity(e) || !pins(e) || !reserve(e)) return false;
    e->parent.watch.observe=parent_health_observe;
    /* Fresh SD only. An installed G22 session has a prior writer. Do not
     * infer its pin from the first observation or silently retry as fresh. */
    if (!prime(e,NULL)) return false;
    local.worker_tach=e->parent.health.tach;
    local.epoch=local.worker_tach.epoch;
    local.publication=local.worker_tach.floor; /* conservative inherited lower bound */
    return true;
}
static void abort_board(struct engine *e) {
    if (e && e->parent.watch.trip) (void)e->parent.watch.trip(&e->parent.health);
    else if (e && e->stop.trip_and_cool) e->stop.trip_and_cool(e->stop.ctx);
}
const struct board_binding g1_board={check,prepare,abort_board};
