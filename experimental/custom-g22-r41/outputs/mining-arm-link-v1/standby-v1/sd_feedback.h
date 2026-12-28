#ifndef G1_SD_FEEDBACK_H
#define G1_SD_FEEDBACK_H
/* SD v4 only. Bind before priming. Caller verifies boot, image and custody.
 * After success parent owns s->fd through trip, recovery and child reap. */
#include "parent_health.h"
#include "sd_initial.h"
#include <fcntl.h>
#include <linux/magic.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>

struct sd_feedback {
    /* Copy of the worker's qualified pre-transfer history, never a new
     * baseline derived from the first callback. Keep its issue fd open. */
    struct g1_issue initial;
    uint64_t boot_ref;
    bool handoff;
    int fd;
    uint64_t dev,ino;
    bool failed;
    void *source;
    uint64_t (*read)(void *,const struct uart_admission *,enum bridge_stage,
                     int,int,struct tg_sample *);
};
/* SD v4 adapter 0 only. Caller supplies a verified same-boot handoff,
 * not a PID lookup. No bus open, pointer selection or command. */
struct sd_issue_pin {
    uint64_t probe_ns,total,commands,faults,changes;
    pid_t writer;
    uint64_t boot_ref; /* Same owner-issued reference as parent and tach. */
    char boot_uuid[37];
};
static inline bool sd_same_boot(const char id[37]) {
    if (id[36]) return false;
    for (unsigned i=0;i<36;i++) {
        bool dash=i==8 || i==13 || i==18 || i==23;
        if (dash ? id[i]!='-' : !((id[i]>='0' && id[i]<='9') ||
            (id[i]>='a' && id[i]<='f'))) return false;
    }
    int fd=open("/proc/sys/kernel/random/boot_id",O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if (fd<0) return false;
    char actual[38];
    ssize_t n=read(fd,actual,sizeof actual);
    return !close(fd) && n==37 && actual[36]=='\n' && !memcmp(id,actual,36);
}
static inline bool sd_issue_route(void) {
    struct stat dt,node;
    return !stat("/sys/firmware/devicetree/base/soc/i2c@01c2ac00",&dt) &&
        !stat("/sys/bus/i2c/devices/i2c-0/of_node",&node) &&
        S_ISDIR(dt.st_mode) && dt.st_ino && dt.st_dev==node.st_dev && dt.st_ino==node.st_ino;
}
/* Discovery is restricted to an exact empty record. Never derive a
 * nonempty pin from the endpoint that is being checked. */
static inline uint64_t sd_empty_probe(int fd) {
    static const char tail[]=" 0 0 0 0 0 0\n";
    char raw[64];
    ssize_t n=pread(fd,raw,sizeof raw,0);
    if (n<6+(ssize_t)sizeof tail-1 || n>=(ssize_t)sizeof raw ||
        memcmp(raw,"G1I1 ",5) || raw[5]=='0' ||
        memcmp(raw+n-(sizeof tail-1),tail,sizeof tail-1)) return 0;
    uint64_t probe=0;
    for (size_t i=5;i<(size_t)n-(sizeof tail-1);++i) {
        unsigned digit=(unsigned)(raw[i]-'0');
        if (digit>9 || probe>(UINT64_MAX-digit)/10) return 0;
        probe=probe*10+digit;
    }
    return probe;
}
static inline bool sd_issue_capture(struct sd_feedback *s,const struct sd_issue_pin *pin,
                                    bool fresh) {
    if (!s || s->failed || s->fd || s->initial.bound || s->initial.failed) return false;
    s->failed=true;
    if (!pin || (fresh ? pin->probe_ns || pin->total : !pin->probe_ns) ||
        pin->commands>pin->total ||
        (pin->total ? pin->changes>=pin->total || pin->writer<=0 :
                      pin->changes || pin->writer || pin->faults) || !pin->boot_ref ||
        !sd_same_boot(pin->boot_uuid) || !sd_issue_route()) return false;
    const char *path="/sys/bus/i2c/devices/i2c-0/g1_issue";
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NONBLOCK|O_NOFOLLOW);
    if (fd<0) return false;
    struct g1_issue h={0};
    struct stat st;
    uint64_t seq=0;
    uint64_t probe=fresh ? sd_empty_probe(fd) : pin->probe_ns;
    if (!pin->total && !fstat(fd,&st))
        h=(struct g1_issue){.bound=true,.fd=fd,.probe_ns=probe,
                            .fs=st.st_dev,.ino=st.st_ino};
    if (fd<=2 || fcntl(fd,F_GETFD)!=FD_CLOEXEC ||
        (pin->total ? !g1_issue_read(&h,fd,pin->writer,0,&seq) : !sd_empty_read(&h)) || h.probe_ns!=probe ||
        h.total!=pin->total || seq!=pin->commands || h.faults!=pin->faults ||
        h.writer_changes!=pin->changes || !sd_issue_route() || stat(path,&st) ||
        st.st_dev!=h.fs || st.st_ino!=h.ino || st.st_uid ||
        !S_ISREG(st.st_mode) || (st.st_mode&07777)!=0400) {
        (void)close(fd);
        return false;
    }
    s->boot_ref=pin->boot_ref;
    s->initial=h;
    s->failed=false;
    return true; /* Parent closes initial.fd after final recovery and reap. */
}
static inline bool sd_issue_acquire(struct sd_feedback *s,const struct sd_issue_pin *pin) {
    return sd_issue_capture(s,pin,false);
}
static inline bool sd_issue_unchanged(const struct sd_feedback *s) {
    struct g1_issue h=s->initial;
    uint64_t seq;
    if (!h.total) return h.fd!=s->fd && sd_empty_read(&h);
    return h.bound && !h.failed && h.fd>2 && h.fd!=s->fd && h.owner>0 &&
        h.total && h.commands>=h.baseline && h.commands<=h.total &&
        g1_issue_read(&h,h.fd,h.owner,h.commands-h.baseline,&seq) &&
        seq==s->initial.commands && h.total==s->initial.total;
}
static inline bool sd_feedback_readback(struct sd_feedback *s,bool initial) {
    static const char good[]="G1F1 6 201 203 204 15 0\n";
    char buf[sizeof good];
    struct stat st;
    struct statfs fs;
    int flags=fcntl(s->fd,F_GETFL);
    if (flags<0 || (flags&(O_ACCMODE|O_PATH))!=O_RDONLY ||
        fcntl(s->fd,F_GETFD)!=FD_CLOEXEC || fstat(s->fd,&st) ||
        !S_ISREG(st.st_mode) || (st.st_mode&07777)!=0400 || st.st_uid ||
        !st.st_ino || fstatfs(s->fd,&fs) || fs.f_type!=SYSFS_MAGIC ||
        (!initial && (s->dev!=st.st_dev || s->ino!=st.st_ino)) ||
        pread(s->fd,buf,sizeof buf,0)!=(ssize_t)sizeof good-1 ||
        memcmp(buf,good,sizeof good-1)) return false;
    if (initial) { s->dev=st.st_dev; s->ino=st.st_ino; }
    return true;
}
static inline uint64_t sd_feedback_observe(void *ctx,const struct uart_admission *a,
    enum bridge_stage stage,int bus,int uart,struct tg_sample *out) {
    struct sd_feedback *s=ctx;
    if (!s || s->failed) return 0;
    s->failed=true;
    if (!a || !out || !s->read || s->fd<=2 || s->fd==bus || s->fd==uart) return 0;
    /* Reject preexisting drift before sampling the board. Keep the
     * second snapshot below so the callback itself is covered too. */
    if (!s->handoff && (stage!=CLAIMING || !sd_issue_unchanged(s))) return 0;
    struct tg_sample x={0};
    uint64_t cap=s->read(s->source,a,stage,bus,uart,&x);
    if (!cap || (x.frame.flags&SV_HIGH_PWM) || !sd_feedback_readback(s,false)) return 0;
    /* Before the first worker acquisition, a quiet mailbox by itself
     * cannot account for transfers completed during fork or priming. */
    if (!s->handoff) {
        if (stage!=CLAIMING || x.frame.bridge_seq!=s->initial.commands ||
            !sd_issue_unchanged(s)) return 0;
        s->handoff=true;
    }
    /* parent_health_observe separately checks tach, guards and expiry. */
    x.frame.flags|=SV_HIGH_PWM;
    *out=x;
    s->failed=false;
    return cap;
}
static inline bool sd_feedback_open(struct parent_health *p,struct sd_feedback *s,struct worker_link *link) {
    if (!p || p->failed) return false;
    p->failed=true;
    if (!link || link->parent || link->slot || link->bound || link->parent_cooling_fd || link->sd_history ||
        p->cooling_fd || p->cooling_ctx ||
        !s || !s->boot_ref || s->boot_ref!=p->boot || p->tach.boot!=p->boot ||
        s->failed || s->fd || s->handoff || p->prime_until || !p->read ||
        p->read==sd_feedback_observe) return false;
    s->failed=true;
    if (!sd_issue_unchanged(s)) return false;
    int fd=open("/sys/bus/platform/devices/1c20800.pinctrl/g1_cooling",
                O_RDONLY|O_CLOEXEC|O_NONBLOCK|O_NOFOLLOW);
    if (fd<0) return false;
    s->fd=fd;
    if (fd<=2 || fd==link->parent_capture_fd || !sd_feedback_readback(s,true)) {
        s->fd=-1;
        (void)close(fd);
        return false;
    }
    s->source=p->board;
    s->read=p->read;
    link->sd_history=&s->initial;
    link->parent_cooling_fd=p->cooling_fd=fd;
    p->cooling_ctx=s;
    p->read=sd_feedback_observe;
    s->failed=p->failed=false;
    return true;
}
/* One pre-fork turn. Service independent protection between calls.
 * Recheck the kernel setting when tach priming completes, before handoff. */
static inline enum g1_tach_result sd_parent_prime(struct parent_health *p,
        struct sd_feedback *s,struct worker_link *link) {
    if (!p || p->failed) return GT_STOP;
    if (!p->cooling_fd && !sd_feedback_open(p,s,link)) return GT_STOP;
    if (!link || link->parent || link->slot || link->bound || !s || s->failed ||
        link->sd_history!=&s->initial || p->cooling_ctx!=s || p->cooling_fd!=s->fd || link->parent_cooling_fd!=s->fd ||
        p->board!=s->source || p->worker || p->pulse) {
        p->failed=true;
        return GT_STOP;
    }
    enum g1_tach_result r=parent_tach_step(p);
    if (r==GT_READY && (!sd_feedback_readback(s,false) ||
        !sd_issue_unchanged(s))) {
        s->failed=p->failed=true;
        return GT_STOP;
    }
    return r;
}
/* Only before fork, after failed priming. These are observation FDs.
 * Never close an inherited or unverified descriptor on a bad binding. */
static inline void sd_abort_start(struct parent_health *p,struct sd_feedback *s,
                                  struct worker_link *link) {
    p->failed=s->failed=true;
    if (link->parent || link->bound || link->slot) return;
    if (s->fd>2 && p->cooling_ctx==s && p->cooling_fd==s->fd &&
        link->parent_cooling_fd==s->fd) {
        (void)close(s->fd);
        s->fd=-1;
        p->cooling_fd=link->parent_cooling_fd=0;
        p->cooling_ctx=NULL;
    }
    if (link->sd_history==&s->initial) link->sd_history=NULL;
    if (s->initial.bound && !s->initial.failed && s->initial.fd>2) {
        (void)close(s->initial.fd);
        s->initial.fd=-1;
        s->initial.failed=true;
    }
}
/* First turn only, after verified boot and continuous custody. An empty
 * adapter alone cannot exclude a driver rebind. Continue with sd_parent_prime.
 * Keep independent protection. On later priming failure use sd_abort_start. */
static inline enum g1_tach_result sd_start(struct parent_health *p,
        struct sd_feedback *s,struct worker_link *link,const struct sd_issue_pin *pin,bool fresh) {
    if (!p || p->failed) return GT_STOP;
    if (!pin || pin->boot_ref!=p->boot || (!fresh && !pin->total) || !link || link->parent || link->slot || link->bound ||
        link->sd_history || p->worker || p->pulse || p->prime_until ||
        !p->boot || p->tach.boot!=p->boot || !p->read || p->cooling_fd) {
        p->failed=true;
        return GT_STOP;
    }
    if (!sd_issue_capture(s,pin,fresh)) {
        p->failed=true;
        return GT_STOP;
    }
    enum g1_tach_result r=sd_parent_prime(p,s,link);
    if (r==GT_STOP) sd_abort_start(p,s,link);
    return r;
}
static inline enum g1_tach_result sd_fresh_start(struct parent_health *p,
        struct sd_feedback *s,struct worker_link *link,const char boot_uuid[37]) {
    struct sd_issue_pin blank={.boot_ref=p?p->boot:0};
    if (boot_uuid) memcpy(blank.boot_uuid,boot_uuid,sizeof blank.boot_uuid);
    return sd_start(p,s,link,boot_uuid?&blank:NULL,true);
}
/* No automatic fallback between an authenticated prior record and a
 * clean boot. A failed match ends this attempt before worker creation. */
static inline enum g1_tach_result sd_resume_start(struct parent_health *p,
        struct sd_feedback *s,struct worker_link *link,const struct sd_issue_pin *pin) {
    return sd_start(p,s,link,pin,false);
}
#endif
