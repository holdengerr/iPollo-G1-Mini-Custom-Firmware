#define _GNU_SOURCE
#include "engine.h"
bool receipts_open(const char *,uint32_t);
bool receipts_ok(void);
bool receipts_close(const struct gp_pool *);
int receipts_audit(const char *);
#include "stage_d_host_math.h"
#include <errno.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <inttypes.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "work.inc"
#define HOME_DIR "/var/run/g1-native"
static volatile sig_atomic_t stopping,worker_pid;
static void terminate(int sig) {
    (void)sig;
    int saved=errno;
    stopping=1;
    if (worker_pid>1) kill(worker_pid,SIGTERM);
    errno=saved;
}
static uint64_t stamp(clockid_t which) {
    struct timespec t;
    if (clock_gettime(which,&t) || t.tv_sec<0) return 0;
    return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
static uint64_t boot_ms(void *unused) {
    (void)unused;
    return stamp(CLOCK_BOOTTIME)/1000000;
}
/* Recheck captured hardware frames without opening devices or a pool. */
static int verify(const char *jobs,const char *results) {
    FILE *a=fopen(jobs,"rb"),*b=fopen(results,"rb");
    if (!a || !b) return 66;
    uint8_t work[GL_WORK],proof[GL_RESULT],first[238];
    unsigned count=0,distinct=0;
    for (;;) {
        size_t n=fread(proof,1,sizeof proof,b);
        if (!n && feof(b) && !ferror(b)) break;
        if (n!=sizeof proof || !gl_inner(proof,sizeof proof) || fseek(a,0,SEEK_SET)) return 65;
        unsigned matches=0;
        uint8_t header[238];
        for (;;) {
            n=fread(work,1,sizeof work,a);
            if (!n && feof(a) && !ferror(a)) break;
            if (n!=sizeof work || !gl_inner(work,sizeof work)) return 65;
            if (!g1_stage_d_cycle(work,proof)) continue;
            if (matches && memcmp(header,work+4,sizeof header)) return 65;
            memcpy(header,work+4,sizeof header);
            ++matches;
        }
        if (!matches) return 65;
        if (!count) memcpy(first,header,sizeof first);
        else if (memcmp(first,header,sizeof first)) distinct=1;
        ++count;
    }
    if (!count || fclose(a) || fclose(b)) return 65;
    printf("{\"verified_frames\":%u,\"multiple_headers\":%s,\"pool_acceptance\":null}\n",
           count,distinct?"true":"false");
    return 0;
}
/* Separate status writer. Fork before opening board handles.
 * Diagnostic loss never blocks the mining protection loop. */
struct report {
    pid_t pid;
    uint64_t elapsed,work;
    time_t when;
    unsigned accepted,rejected,verified,unknown,stale;
    uint64_t uptime,age;
    bool connected,sensor,fan;
    unsigned code,rpm[4];
    uint64_t fan_ms,sensor_ms;
    char endpoint[INET6_ADDRSTRLEN+10];
};
static int publish(int fd,pid_t parent) {
    struct report r;
    int dir=open(HOME_DIR,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    struct stat st;
    if (dir<0 || fstat(dir,&st) || st.st_uid || (st.st_mode&0022)) return 1;
    for (;;) {
        ssize_t n=recv(fd,&r,sizeof r,MSG_TRUNC);
        if (!n) return 0;
        if (n!=sizeof r || r.pid!=parent || !r.elapsed) return 1;
        int out=openat(dir,"engine.new",O_CREAT|O_EXCL|O_WRONLY|O_NOFOLLOW,0600);
        if (out<0) return 1;
        char age[40]="null";
        if (r.verified) snprintf(age,sizeof age,"%" PRIu64,r.age);
        char fields[512];
        int z=snprintf(fields,sizeof fields,
            "\"version\":\"ARM mining review 1\",\"owner\":\"g1-engine\","
            "\"pool_host\":%s%s%s,\"sensor_valid\":%s,\"temperature_code\":%u,"
            "\"sensor_age_s\":%.3f,\"fan_valid\":%s,\"fan_age_s\":%.3f,"
            "\"fan_rpm\":[%u,%u,%u,%u],",
            r.endpoint[0]?"\"":"",r.endpoint[0]?r.endpoint:"null",r.endpoint[0]?"\"":"",
            r.sensor?"true":"false",r.code,r.sensor_ms/1000.0,r.fan?"true":"false",
            r.fan_ms/1000.0,r.rpm[0],r.rpm[1],r.rpm[2],r.rpm[3]);
        if (z<=0 || (size_t)z>=sizeof fields) return 1;
        int rc=dprintf(out,"{%s\"pid\":%ld,\"sampled_at\":%lld,\"uptime\":%" PRIu64 ",\"stale\":%u,\"last_verified_age_s\":%s,\"pool_connected\":%s,"
            "\"accepted\":%u,\"rejected\":%u,\"unknown\":%u,\"accepted_difficulty\":%" PRIu64
            ",\"verified_per_min\":%.4f,\"accepted_difficulty_per_min\":%.4f,"
            "\"elapsed_ms\":%" PRIu64 "}\n",fields,(long)parent,(long long)r.when,
            r.uptime,r.stale,age,r.connected?"true":"false",r.accepted,r.rejected,r.unknown,r.work,
            r.verified*60000.0/r.elapsed,r.work*60000.0/r.elapsed,r.elapsed);
        if (close(out) || rc<0 || renameat(dir,"engine.new",dir,"engine.json")) return 1;
    }
}
static void report(int fd,unsigned verified,uint64_t latest,struct engine *e,uint64_t start,uint64_t now) {
    struct gp_pool *p=&e->host.pool;
    struct report r={.pid=getppid(),.elapsed=(now-start)/1000000,.when=time(NULL),
        .accepted=p->accepted,.rejected=p->rejected,.unknown=p->unknown,.work=p->accepted_work,
        .connected=e->slot.worker.authenticated && p->pool};
    const struct tg *gate=&e->reactor.gate;
    const struct sv *sv=&gate->supervisor;
    const struct sv_frame *frame=&sv->last;
    uint64_t ms=now/1000000;
    if (gate->attached && !sv->fault && sv->phase==SV_ACTIVE &&
        e->owner.power.state==MINING && !e->owner.tripped && ms>=frame->now) {
        if ((frame->flags&SV_TACH) && frame->tach && ms>=frame->tach && ms-frame->tach<12000) {
            r.fan=true;
            r.fan_ms=ms-frame->tach;
            memcpy(r.rpm,frame->rpm,sizeof r.rpm);
        }
        if ((frame->flags&SV_SENSOR1) && gate->selected && frame->thermal &&
            ms>=frame->thermal && ms-frame->thermal<=1000 && frame->sensor1==gate->bcd) {
            unsigned b=frame->sensor1;
            r.sensor_ms=ms-frame->thermal;
            r.code=(b>>12)*1000+((b>>8)&15)*100+((b>>4)&15)*10+(b&15);
            r.sensor=true;
        }
    }
    struct pool_settings cfg;
    if (e->owner.bound && pool_settings_read(bundle_get(e->owner.bound,SETTINGS),&cfg)) {
        char ip[INET6_ADDRSTRLEN];
        struct sockaddr_in a;
        struct sockaddr_in6 b;
        memcpy(&a,&cfg.address,sizeof a);
        memcpy(&b,&cfg.address,sizeof b);
        if (a.sin_family==AF_INET && inet_ntop(AF_INET,&a.sin_addr,ip,sizeof ip))
            snprintf(r.endpoint,sizeof r.endpoint,"%s:%u",ip,ntohs(a.sin_port));
        else if (b.sin6_family==AF_INET6 && inet_ntop(AF_INET6,&b.sin6_addr,ip,sizeof ip))
            snprintf(r.endpoint,sizeof r.endpoint,"[%s]:%u",ip,ntohs(b.sin6_port));
    }
    r.verified=verified;
    r.uptime=boot_ms(NULL)/1000;
    r.age=(now-latest)/1000000000;
    r.stale=e->slot.worker.scheduler.stale;
    if (r.rejected<r.stale) return;
    r.rejected-=r.stale;
    if (r.elapsed && r.when>0) (void)send(fd,&r,sizeof r,MSG_DONTWAIT|MSG_NOSIGNAL);
}
/* Only after stop and release. Verify each accepted witness against its
 * original ledger row, not the current job ring. Preserve exact frames. */
static bool evidence(struct engine *e) {
    for (unsigned i=0;i<2;i++) {
        const struct gp_witness *w=&e->host.pool.distinct[i];
        const struct gp_receipt *r=&w->receipt;
        if (!r->request) break;
        struct pl_record row;
        if (!pl_get(e->device.ledger,w->row,&row) || row.verdict!=GL_ADMITTED ||
            row.job.session!=r->session || row.job.id!=r->job || row.proof_id!=r->proof ||
            row.job.pool!=r->pool || row.job.assignment!=r->assignment ||
            row.job.epoch!=r->epoch || row.job.height!=r->height ||
            row.job.difficulty!=r->difficulty || memcmp(row.job.work+4,w->header,238) ||
            !g1_stage_d_cycle(row.job.work,row.proof)) return false;
        char path[512];
        int n=snprintf(path,sizeof path,"%s.accept-%u",e->ledger_path,i+1);
        if (n<=0 || (size_t)n>=sizeof path) return false;
        int fd=open(path,O_CREAT|O_WRONLY|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
        if (fd<0) return false;
        bool ok=dprintf(fd,"G1A1 row=%u session=%u job=%u proof=%u pool=%" PRIu64
            " assignment=%" PRIu64 " job_id=%" PRIu64 " request=%u difficulty=%" PRIu64 "\n",
            w->row,r->session,r->job,r->proof,r->pool,r->assignment,r->job_id,r->request,r->difficulty)>0 &&
            write(fd,row.job.work,GL_WORK)==GL_WORK && write(fd,row.proof,GL_RESULT)==GL_RESULT && !fsync(fd);
        if (close(fd) || !ok) return false;
    }
    return true;
}
static bool child(struct engine *e,int channel,int log) {
    struct device *v=&e->device;
    struct owner *o=&e->owner;
    struct power *p=&o->power;
    uint64_t start=stamp(CLOCK_MONOTONIC),last=start;
    if (!start || !mining_child(&e->mining,v) ||
        !control_boot(&e->control,o,e->parent.journal_path,e->revoke,boot_ms,e->context,e->stop)) return false;
    v->ledger=pl_open(e->ledger_path,PL_MAX,true);
    if (!v->ledger || !receipts_open(e->ledger_path,v->image.id)) goto fault;
    unsigned verified=0,cursor=0;
    uint64_t latest=0;
    bool requested=false,ending=false,handed=false;
    for (;;) {
        struct sample s={0};
        struct demand d;
        uint64_t now=stamp(CLOCK_MONOTONIC);
        if (!receipts_ok() || !now || now<last || now>=e->end_ns || o->tripped || p->fault) goto fault;
        if (!stopping && !ending && !e->slot.init.ready &&
            p->state!=STOPPING && p->state!=RUNDOWN &&
            !board_startup_tach(now)) goto fault;
        int available=e->sample(e->context,o,&s);
        if (available<0 || available>1) goto fault;
        if (stopping && !ending) {
            ending=true;
            if (p->state!=STOPPING && p->state!=RUNDOWN && p->state!=STANDBY &&
                !owner_request(o,p->epoch,p->transition,STOP,boot_ms(NULL),0)) goto fault;
        }
        /* Revocation cancels pool and ledger work. Reap it without waiting
         * on the connection thread or storage inside the protection loop. */
        if ((p->state==STOPPING || p->state==RUNDOWN) && o->pending) {
            if (o->pending!=&e->slot.worker || !e->slot.worker.ended) goto fault;
            (void)foreground_reap(&e->slot.worker);
            if (o->settlement_failed || e->slot.worker.failed_settlement) goto fault;
        }
        if (p->state==INITIALIZING && !e->mining.attempted) {
            enum link_result rc=mining_arm(&e->mining,v,channel,e->end_ns);
            if (rc==LINK_FAIL) goto fault;
            if (rc==LINK_WAIT) continue;
        }
        enum activation_result rc=device_step(v,available?&s:NULL,&d);
        if (rc==ACT_TRIP || d.emergency_trip || o->tripped || p->fault) goto fault;
        if (requested && (p->state==STOPPING || p->state==RUNDOWN)) ending=true;
        if (ending && stopping && !handed && p->state==RUNDOWN && o->custody &&
            !o->pending && e->slot.worker.reaped && e->slot.worker.begun) {
            if (!device_handoff(v) || !e->mining.guard.retired ||
                !e->mining.io.closed || !e->passive_worker(e) ||
                send(channel,"U",1,MSG_DONTWAIT|MSG_NOSIGNAL)!=1) goto fault;
            handed=true;
        }
        if (cursor<pl_count(v->ledger)) {
            struct pl_record row;
            if (!pl_get(v->ledger,cursor++,&row)) goto fault;
            if (row.verdict==GL_ADMITTED && row.job.session==v->image.id) { ++verified; latest=now; }
        }
        if (now-last>=1000000000) { report(log,verified,latest,e,start,now); last=now; }
        if (p->state!=STANDBY || p->observed<=p->entered) continue;
        if (ending) {
            if (o->pending || o->custody) continue;
            if (!owner_finish(o)) goto fault;
            control_close(&e->control);
            bool ok=receipts_close(&e->host.pool);
            ok=evidence(e) && ok;
            ok=board_trace_close(e) && ok;
            ok=work_export(e->ledger_path,v->image.id) && ok;
            return !pl_close(v->ledger) && ok;
        }
        if (requested || stopping || !owner_bind_reviewed(o,p->epoch,p->transition,
            e->stage,e->proposals,e->approval,e->approved)) goto fault;
        uint64_t ms=boot_ms(NULL);
        if (!ms || !v->start_budget_ms || ms>UINT64_MAX-v->start_budget_ms ||
            !owner_request(o,p->epoch,p->transition,START,ms,ms+v->start_budget_ms)) goto fault;
        requested=true;
    }
fault:
    owner_trip(o);
    return false;
}
static bool supervise(struct engine *e,pid_t pid,int fd) {
    struct linked_parent *p=&e->parent;
    struct uart_admission ad={0};
    bool ready=false;
    for (;;) {
        uint64_t lease=e->protect(p),now=stamp(CLOCK_MONOTONIC);
        if (stopping || !now || lease<=now || now>=e->end_ns) return false;
        enum link_result rc=ready?linked_offer(fd,true,e->end_ns,&ad):linked_ready(fd,false,e->end_ns);
        if (rc==LINK_FAIL) return false;
        if (rc==LINK_WAIT) {
            if (parent_tach_step(&p->health)!=GT_READY) return false;
            continue;
        }
        if (ready) return linked_parent_run(p,&e->mining.link,pid,ad,lease,e->end_ns);
        if (!linked_admission(p,e->device.generation,e->device.image.id,e->end_ns,&ad)) return false;
        ready=true;
    }
}
static bool run(struct engine *e,int log) {
    struct device *v=&e->device;
    v->owner=&e->owner; v->slot=&e->slot; v->control=&e->control;
    v->host=&e->host; v->bus=-1;
    e->slot.init.owner=&e->owner; e->slot.init.reactor=&e->reactor;
    e->slot.init.uart=&e->uart; e->uart.fd=-1;
    if (!g1_board.prepare(e) || !e->passive_worker || !e->passive_lease || !e->sample || !e->protect || !e->revoke ||
        !v->image.id || !v->generation || !e->ledger_path || !e->parent.journal_path ||
        !e->end_ns || !mining_prepare(&e->mining,&e->parent)) goto fail;
    int pair[2];
    if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC|SOCK_NONBLOCK,0,pair) || stopping) goto fail;
    pid_t parent=getpid(),pid=fork();
    if (pid<0) goto fail;
    if (!pid) {
        if (close(pair[0]) || prctl(PR_SET_PDEATHSIG,SIGTERM) || getppid()!=parent) _exit(1);
        _exit(child(e,pair[1],log)?0:1);
    }
    worker_pid=pid;
    close(pair[1]);
    bool ok=supervise(e,pid,pair[0]);
    bool notified=false;
    if (!ok) { g1_board.abort(e); kill(pid,SIGTERM); }
    int result=0;
    pid_t got;
    for (;;) {
        got=waitpid(pid,&result,WNOHANG);
        if (got==pid || (got<0 && errno!=EINTR)) break;
        uint64_t now=stamp(CLOCK_MONOTONIC);
        if (!now || now>=e->end_ns ||
            (ok?e->passive_lease:e->protect)(&e->parent)<=now) goto fail;
        if (ok && stopping && !notified) {
            char byte;
            ssize_t n=recv(pair[0],&byte,1,MSG_DONTWAIT|MSG_TRUNC);
            if (n<0 && errno!=EAGAIN && errno!=EINTR) goto fail;
            if (n>0) {
                if (n!=1 || byte!='U' || !e->parent.parent.guard.retired) goto fail;
                int out=open(HOME_DIR "/uart.new",O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
                if (out<0 || dprintf(out,"%ld\n",(long)getpid())<=0 || close(out) ||
                    rename(HOME_DIR "/uart.new",HOME_DIR "/uart-released")) goto fail;
                notified=true;
            }
        }
        struct timespec delay={0,1000000};
        nanosleep(&delay,NULL);
    }
    close(pair[0]);
    worker_pid=0;
    if (!ok || got!=pid || !WIFEXITED(result) || WEXITSTATUS(result) ||
        !worker_link_release(&e->mining.link,&e->parent.health,got,&e->parent.approved)) goto fail;
    return true;
fail:
    g1_board.abort(e);
    return false;
}
#include "replay.inc"
int main(int argc,char **argv) {
    if (argc==3 && !strcmp(argv[1],"trace")) return trace_audit(argv[2],false);
    if (argc==3 && !strcmp(argv[1],"counts")) return trace_audit(argv[2],true);
    if (argc==3 && !strcmp(argv[1],"audit")) return receipts_audit(argv[2]);
    if (argc==4 && !strcmp(argv[1],"verify")) return verify(argv[2],argv[3]);
    if (argc!=2 || (strcmp(argv[1],"check") && strcmp(argv[1],"run"))) {
        fputs("g1-engine check | run | audit LEDGER | trace FILE.obs | counts FILE.obs | verify WORK.frames RESULT.frames\n",stderr);
        return 64;
    }
    if (!g1_board.check || !g1_board.prepare || !g1_board.abort) {
        fputs("Not commissioned. Missing qualified G22 clock, guard and board protection binding.\n",stderr);
        return 78;
    }
    static struct engine e;
    if (g1_board.check(&e) || geteuid()) return 78;
    if (!strcmp(argv[1],"check")) return 0;
    umask(0077);
    int lock=open(HOME_DIR "/engine.lock",O_CREAT|O_NOFOLLOW|O_CLOEXEC|O_RDWR,0600);
    if (lock<0 || flock(lock,LOCK_EX|LOCK_NB)) return 73;
    struct sigaction sa={.sa_handler=terminate};
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGTERM,&sa,NULL) || sigaction(SIGINT,&sa,NULL)) return 71;
    int fds[2];
    if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,fds)) return 71;
    pid_t self=getpid(),logger=fork();
    if (logger<0) return 71;
    if (!logger) {
        close(lock); close(fds[0]);
        _exit(publish(fds[1],self));
    }
    close(fds[1]);
    bool ok=run(&e,fds[0]);
    close(fds[0]);
    return ok?0:1;
}
