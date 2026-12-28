#define _GNU_SOURCE
#include "tp_pool.h"
#include "wire.h"
#include "stage_d_host_math.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/vfs.h>
#include <linux/magic.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define RUN "/var/run/g1-tuned/"
#ifdef TUNED_PILOT
/* Explicit attended, volatile session. Export the ledger before reboot. */
#define STORE RUN "runs"
#define SETTINGS RUN "pool.approved"
#define WINDOW_MS 300000
#else
#define STORE "/var/lib/g1-native/runs"
#define SETTINGS "/etc/g1m/approval/pool.approved"
#define WINDOW_MS 900000
#endif
#define MS 1000000ULL
bool receipts_open(const char *,uint32_t);
bool receipts_ok(void);
bool receipts_close(const struct gp_pool *);
void mining_receipt(const struct gp_receipt *,unsigned);
int receipts_audit(const char *);
int archive_verify(const char *,const char *);
static volatile sig_atomic_t stopping;
static void stop(int s) { stopping=s; }
static uint64_t ns(clockid_t id) {
    struct timespec t;
    if(clock_gettime(id,&t)) _exit(70);
    return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
static uint64_t now(void) { return ns(CLOCK_MONOTONIC); }
static uint64_t boot(void) { return ns(CLOCK_BOOTTIME)/1000000000; }
static struct tp_pool pool;
static struct gp_pool totals;
static struct pl_ledger *ledger;
static struct gp_receipt pending[GP_PENDING];
static struct tw_rx rx;
static int uart=-1;
static uint32_t session,epoch,issued;
static struct gp_job next;
struct dispatch { struct gp_job j; struct ad_job a; uint64_t start; };
static struct dispatch jobs[TP_LIVE];
enum { CAP=16 };
static struct item {
    struct tw_frame frame;
    struct dispatch origin;
    uint32_t id,row;
    bool saved;
} queue[CAP];
struct result_sample { uint64_t read_ns; uint32_t sequence,job,field; };
static struct result_sample rate_samples[128];
static unsigned rate_count;
static unsigned head,count,peak,proofs,duplicate,late,unmatched,obsolete,sent,stale,coalesced,acks,statuses;
static uint64_t started,active,thermal,thermal_boot,last_ack,max_ack,max_status,verify_ns;
static unsigned code;
#include "boundaries.inc"
#ifdef WORK_CAPTURE
#include "work.inc"
#endif
static bool private_dir(const char *path) {
    struct stat s;
    return !lstat(path,&s) && S_ISDIR(s.st_mode) && !s.st_uid && (s.st_mode&0777)==0700;
}
static bool allowed(const char *path) {
    FILE *f=fopen(path,"re");
    if(!f) return false;
    long pid;
    uint64_t t;
    int n=fscanf(f,"%ld %"SCNu64,&pid,&t);
    fclose(f);
    return n==2 && pid==getpid() && boot()-t<=3;
}
static bool ready(void) { return allowed(RUN "ready") && access(RUN "release",F_OK)<0 && errno==ENOENT; }
static bool health(void) {
    FILE *f=fopen(RUN "health.tmp","we");
    if(!f) return false;
    int n=fprintf(f,"%ld %"PRIu64" %"PRIu64" %u\n",(long)getpid(),boot(),thermal_boot,code);
    return !fclose(f) && n>0 && !rename(RUN "health.tmp",RUN "health");
}
static bool serial(void) {
#ifdef HELD_HANDOFF
    const int access_mode=O_RDONLY;
#else
    const int access_mode=O_RDWR;
#endif
    uart=open("/dev/ttyS1",access_mode|O_NONBLOCK|O_CLOEXEC|O_NOCTTY|O_NOFOLLOW);
    struct stat s;
    struct termios a;
    if(uart<0 || fstat(uart,&s) || !S_ISCHR(s.st_mode) || s.st_rdev!=makedev(4,65) ||
       flock(uart,LOCK_EX|LOCK_NB) || ioctl(uart,TIOCEXCL) || tcgetattr(uart,&a)) return false;
    cfmakeraw(&a);
    a.c_cflag&=~(CSTOPB|CRTSCTS|HUPCL);
    a.c_cflag|=CLOCAL|CREAD;
    a.c_cc[VMIN]=1;
    a.c_cc[VTIME]=0;
    int waiting;
    return !cfsetspeed(&a,B4000000) && !tcsetattr(uart,TCSANOW,&a) &&
        !tcgetattr(uart,&a) && cfgetospeed(&a)==B4000000 &&
        !(a.c_cflag&(PARENB|CSTOPB|CRTSCTS)) && (a.c_cflag&CSIZE)==CS8 &&
        !ioctl(uart,FIONREAD,&waiting) && !waiting;
}
static bool tx(const uint8_t *p,size_t len) {
#ifdef HELD_HANDOFF
    (void)p; (void)len;
    return false;
#else
    return !stopping && write(uart,p,len)==(ssize_t)len;
#endif
}
static unsigned algo_reply,rx_fault,control_word,rx_errno,rx_bytes;
static bool receive_frames(void) {
    uint8_t buf[512];
    /* Match the proven native receiver. Only read after readiness,
     * while draining partial frames on quiet turns too. */
    struct pollfd p={uart,POLLIN,0};
    int r=poll(&p,1,0);
    if((r<0 && errno!=EINTR) || (p.revents&(POLLHUP|POLLERR|POLLNVAL))) {
        rx_fault=1; rx_errno=r<0?errno:p.revents; return false;
    }
    ssize_t n=0;
    if(r>0 && (p.revents&POLLIN)) {
        n=read(uart,buf,sizeof buf);
        if(!n || (n<0 && errno!=EAGAIN && errno!=EINTR)) {
            rx_fault=2; rx_errno=n<0?errno:0; return false;
        }
        if(n>0) rx_bytes+=(unsigned)n;
    }
    if(n<0) n=0;
    uint64_t t=now();
    struct tw_frame f;
    for(ssize_t i=-1;i<n;i++) {
        int event=i<0?tw_drain(&rx,t,&f):tw_feed(&rx,buf[i],t,&f);
        while(event) {
            if(event<0) { rx_fault=3; return false; }
            if(event==2) {
                if(!tx(tw_nack,8)) { rx_fault=4; return false; }
                last_ack=now();
                mark("nack_write",last_ack,0,0,0,0,rx.crc_bad);
            } else if(f.type==3) {
                /* Installed algorithm-select receipt shares type 03 with
                 * periodic status. Exact archived reply, never thermal credit.
                 * Repetition, late receipt or any other malformed code trips. */
                static const uint8_t selected[]={255,85,3,0,164,164,191,8};
                if(!algo_reply && rx.valid==1 && issued==1 && !statuses &&
                   f.read_ns-active<1000*MS && !memcmp(f.bytes,selected,sizeof selected)) {
                    algo_reply=1;
                    event=tw_drain(&rx,t,&f);
                    continue;
                }
                if(!f.sensor_valid || f.code>=1850 || f.read_ns<active ||
                   f.read_ns-thermal>=20000*MS) { rx_fault=5; control_word=((unsigned)f.bytes[4]<<8)|f.bytes[5]; return false; }
                if(f.read_ns-thermal>max_status) max_status=f.read_ns-thermal;
                thermal=f.read_ns;
                thermal_boot=(ns(CLOCK_BOOTTIME)-(now()-thermal))/1000000000;
                code=f.code;
                statuses++;
                mark("sensor",thermal,0,0,0,0,code);
            } else if(f.type==1) {
                control_word=((unsigned)f.bytes[4]<<8)|f.bytes[5];
                mark("work_reply",f.read_ns,0,0,0,0,control_word);
                if(control_word!=0xa1a1) { rx_fault=6; return false; }
            } else if(f.type==4) {
                mark("received",f.read_ns,0,0,proofs+1,0,count);
                if(count==CAP) { rx_fault=7; return false; }
                queue[(head+count++)%CAP]=(struct item){.frame=f,.id=++proofs};
                if(count>peak) peak=count;
                mark("host_queue",t,0,0,proofs,0,count);
                if(!tx(tw_ack,8)) { rx_fault=8; return false; }
                acks++;
                last_ack=now();
                mark("ack_write",last_ack,0,0,proofs,0,last_ack-f.read_ns);
                if(last_ack-f.read_ns>max_ack) max_ack=last_ack-f.read_ns;
            }
            event=tw_drain(&rx,t,&f);
        }
    }
    parser_changes(t);
    return true;
}
#ifdef MATCHED_RUN
/* The operator writes its original /proc/uptime entry second into the
 * fresh private staging directory. Never extend the external 257 s cap. */
static bool fits_window(void) {
#ifdef WORK_CAPTURE
    FILE *f=fopen("/tmp/g1-native-work/entry","re");
#elif defined(RECOVERY_RUN)
    FILE *f=fopen("/tmp/g1-native-recovery/entry","re");
#elif defined(REPLACE_RUN)
    FILE *f=fopen("/tmp/g1-native-replace/entry","re");
#elif defined(PHASE_RUN)
    FILE *f=fopen("/tmp/g1-native-phase/entry","re");
#else
    FILE *f=fopen("/tmp/g1-native-matched/entry","re");
#endif
    if(!f) return false;
    uint64_t entry=0;
    int n=fscanf(f,"%10"SCNu64,&entry);
    bool exact=n==1 && fgetc(f)=='\n' && fgetc(f)==EOF && !ferror(f);
    fclose(f);
    uint64_t t=boot();
    return exact && entry && t>=entry && t-entry<257 &&
           (t-entry+1)*1000 + GRAPH_DURATION_MS + 10000 <= 257000;
}
#endif
static bool dispatch(void) {
    if(!next.assignment) return true;
    int out;
    if(ioctl(uart,TIOCOUTQ,&out)) return false;
    if(out || now()-last_ack<2*MS || rx.used) return true;
    for(unsigned i=0;i<TP_LIVE;i++)
        if(jobs[i].a.id && !memcmp(next.header,jobs[i].j.header,238)) return false;
    struct dispatch d={.j=next,.a={.id=issued+1,.epoch=epoch,.session=session,
        .pool=next.pool,.assignment=next.assignment,.height=next.height,
        .deadline_ms=next.deadline_ms,.difficulty=next.difficulty,.started=true}};
    if(getrandom(d.j.seed,8,GRND_NONBLOCK)!=8 ||
       !tw_work(d.a.work,d.j.header,d.j.seed,1) || !ready() ||
       (int32_t)(next.deadline_ms-(uint32_t)(now()/MS))<=0) return false;
    if(!issued) {
#ifdef MATCHED_RUN
        if(!fits_window() || stopping || !ready()) return false;
#endif
        thermal=active=now();
        if(!tx(tw_algo,8)) return false;
    }
    d.start=now();
#ifdef WORK_CAPTURE
    if(stopping) return false;
    ssize_t written=write(uart,d.a.work,TW_WORK);
    work_capture(d.start,d.a.id,d.j.assignment,d.a.work,TW_WORK,(int)written);
    if(written!=TW_WORK) return false;
#else
    if(!tx(d.a.work,TW_WORK)) return false;
#endif
    if(issued) mark("replacement",d.start,issued,jobs[(issued-1)%TP_LIVE].j.assignment,0,0,d.a.id);
    mark("dispatch",d.start,d.a.id,d.j.assignment,0,0,d.j.difficulty);
    mark("dispatch_written",now(),d.a.id,d.j.assignment,0,0,d.j.job_id);
    jobs[issued++%TP_LIVE]=d;
    next.assignment=0;
    return true;
}

static bool process(void) {
    if(!count) return true;
    struct item *q=&queue[head];
    struct dispatch *d=&q->origin;
    if(!d->a.id) {
        uint64_t t=now();
        for(unsigned i=0;i<TP_LIVE;i++) {
            if(!jobs[i].a.id || jobs[i].start>q->frame.read_ns ||
               !g1_stage_d_cycle(jobs[i].a.work,q->frame.bytes)) continue;
            if(d->a.id) {
                mark("ambiguous",now(),d->a.id,d->j.assignment,q->id,0,jobs[i].a.id);
                return false;
            }
            *d=jobs[i];
        }
        verify_ns+=now()-t;
        if(!d->a.id) {
            mark("no_verified_binding",now(),0,0,q->id,0,issued);
            unmatched++; goto done;
        }
        mark("verified",now(),d->a.id,d->j.assignment,q->id,0,d->j.difficulty);
        if(rate_count<128) rate_samples[rate_count++]=(struct result_sample){
            q->frame.read_ns,q->id,d->a.id,((unsigned)q->frame.bytes[182]<<8)|q->frame.bytes[183]};
        if(d->a.id!=issued && jobs[(issued-1)%TP_LIVE].start<=q->frame.read_ns) late++;
    }
    if(!q->saved) {
        enum gl_verdict v=pl_commit(ledger,&d->a,q->id,q->frame.bytes);
        if(v==GL_BUSY) return !pl_failed(ledger);
        if(v==GL_DUP) { mark("duplicate",now(),d->a.id,d->j.assignment,q->id,0,pl_count(ledger)); duplicate++; goto done; }
        if(v!=GL_ADMITTED) return false;
        q->row=pl_count(ledger)-1;
        q->saved=true;
        mark("ledger_row",now(),d->a.id,d->j.assignment,q->id,0,q->row);
    }
    uint32_t req;
    int rc=tp_submit(&pool,&d->j,q->frame.bytes,q->row+1,&req);
    if(!rc) return true;
    if(rc==-2) {
        uint64_t at=now();
        mark((int32_t)(d->j.deadline_ms-(uint32_t)(at/MS))<=0?"expired":"assignment_revoked",
             at,d->a.id,d->j.assignment,q->id,0,q->row);
        obsolete++; goto done;
    }
    if(rc!=1) return false;
    unsigned i=0;
    while(i<GP_PENDING && pending[i].request) i++;
    if(i==GP_PENDING) return false;
    mark("submit_queued",now(),d->a.id,d->j.assignment,q->id,req,d->j.difficulty);
    pending[i]=(struct gp_receipt){.request=req,.ledger_row=q->row,.session=session,
        .job=d->a.id,.proof=q->id,.epoch=d->a.epoch,.difficulty=d->j.difficulty,
        .pool=d->j.pool,.assignment=d->j.assignment,.job_id=d->j.job_id,.height=d->j.height};
done:
    mark("host_retire",now(),d->a.id,d->j.assignment,q->id,0,count-1);
    head=(head+1)%CAP;
    count--;
    return true;
}
#ifdef TUNED_PILOT
static uint8_t first_header[238];
static bool two_challenges;
#endif
static bool event(const struct tp_event *e) {
    if(e->token) {
        unsigned i=0;
        while(i<GP_PENDING && pending[i].request!=e->request) i++;
        if(i==GP_PENDING || pending[i].ledger_row+1!=e->token) return false;
        struct gp_receipt *r=&pending[i];
        mark(e->sent?"socket_written":e->canceled?"canceled_unsent":
             e->kind==GPP_ACCEPT?"accepted":e->kind==GPP_STALE?"stale":"rejected",
             now(),r->job,r->assignment,r->proof,r->request,r->difficulty);
        if(e->sent) { r->sent_ms=e->at_ms; sent++; }
        else {
            if(e->canceled) obsolete++;
            else if(e->kind==GPP_ACCEPT) {
                if(UINT64_MAX-totals.accepted_work<r->difficulty) return false;
#ifdef TUNED_PILOT
                struct pl_record row;
                if(!pl_get(ledger,r->ledger_row,&row) || row.proof_id!=r->proof ||
                   row.job.assignment!=r->assignment || row.verdict!=GL_ADMITTED) return false;
                if(!totals.accepted) memcpy(first_header,row.job.work+4,sizeof first_header);
                else if(memcmp(first_header,row.job.work+4,sizeof first_header)) two_challenges=true;
#endif
                totals.accepted_work+=r->difficulty;
                totals.accepted++;
                mining_receipt(r,1);
            } else if(e->kind==GPP_STALE || e->kind==GPP_REJECT) {
                totals.rejected++;
                stale+=e->kind==GPP_STALE;
                mining_receipt(r,e->kind==GPP_STALE?3:2);
            } else return false;
            r->request=0;
        }
    }
    if(e->kind==GPP_JOB || e->kind==GPP_TEMPLATE) {
        if(next.assignment) {
            mark("superseded_before_dispatch",now(),0,next.assignment,0,0,e->job.assignment);
            coalesced++;
        }
        mark(e->clean?"clean_job":"job",now(),0,e->job.assignment,0,0,e->job.job_id);
#ifdef REPLACE_RUN
        mark("pool_policy",now(),0,e->job.assignment,0,0,((uint64_t)e->job.height<<32)|e->policy);
#endif
        next=e->job;
        epoch+=e->clean;
    }
    return true;
}
static int loop(void) {
    uint64_t heartbeat=0;
    while(!stopping && now()-started<WINDOW_MS*MS) {
#ifdef GRAPH_WINDOW
#ifndef GRAPH_DURATION_MS
#define GRAPH_DURATION_MS 130000
#endif
        if(active && now()-active>=GRAPH_DURATION_MS*MS) return 0;
#endif
#ifdef PHASE_RUN
        if(!ready()) {
            /* S29 publishes release before removing ready and signalling us.
             * This observation alone cannot certify a successful shutdown. */
            mark(access(RUN "release",F_OK)==0?"release_seen":"permit_lost",
                 now(),0,0,0,0,71);
            return 71;
        }
        if(!receipts_ok()) {
            mark("receipt_fault",now(),0,0,0,0,85);
            return 85;
        }
        if(pl_collect(ledger)==GL_ERROR) {
            mark("ledger_fault",now(),0,0,0,0,86);
            return 86;
        }
#else
        if(!ready() || !receipts_ok() || pl_collect(ledger)==GL_ERROR) return 71;
#endif
        if(now()-heartbeat>=400*MS) {
            if(!health()) return 72;
            heartbeat=now();
        }
        if(active && now()-thermal>=20000*MS) { rx_fault=9; return 73; }
        if(active && !receive_frames()) return 73;
        int budget=8;
        while(budget) {
            struct tp_event e={0};
            int r=tp_pump(&pool,&e);
            if(r<0 || (r && !event(&e))) return 74;
            if(!r) break;
            budget--;
        }
#ifdef TUNED_PILOT
#ifndef GRAPH_WINDOW
        if(two_challenges) return 0;
#endif
#endif
        if(next.assignment && budget && !pool.used) {
            if(!pool.authenticated || (uart<0 && !serial())) return 75;
#ifdef HELD_HANDOFF
            /* Exercise monitor recovery at the first would-be work dispatch.
             * The descriptor is read-only and this binary has no UART writer. */
            if(!issued) {
                fprintf(stderr,"held_exit monotonic_ns=%"PRIu64" height=%u\n",now(),next.height);
                return 83;
            }
#endif
            if(!dispatch()) return 75;
        }
        if(issued && (int32_t)(jobs[(issued-1)%TP_LIVE].j.deadline_ms-(uint32_t)(now()/MS))<=0) return 76;
        if(!process()) return 77;
        struct pollfd fd[]={{uart,POLLIN,0},{pool.fd,tp_events(&pool),0},{pl_wait_fd(ledger),POLLIN,0}};
        if(poll(fd,3,budget?2:0)<0 && errno!=EINTR) return 78;
        for(unsigned i=0;i<3;i++) if(fd[i].revents&(POLLHUP|POLLERR|POLLNVAL)) return 79;
    }
    return 0;
}
static bool connect_pool(void) {
    unsigned char buf[561];
    struct stat s;
    int fd=open(SETTINGS,O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
    if(fd<0 || fstat(fd,&s) || !S_ISREG(s.st_mode) || s.st_uid || (s.st_mode&0777)!=0400 ||
       s.st_size<1 || s.st_size>560 || read(fd,buf,sizeof buf)!=s.st_size || close(fd)) return false;
    struct pool_settings cfg;
    bool ok=pool_settings_read((struct bytes){buf,s.st_size},&cfg) &&
            !tp_open(&pool,&cfg,session,now()/MS+4500);
    explicit_bzero(buf,sizeof buf);
    return ok;
}
#ifdef TUNED_PILOT
/* Pilot commissioning before handing over the UART. No UART, no ASIC
 * command, no journal and no submit path. Only the configured pool. */
static int pool_check(void) {
    struct rlimit zero={0,0};
    if(geteuid() || !private_dir(RUN) || setrlimit(RLIMIT_CORE,&zero) ||
       getrandom(&session,4,GRND_NONBLOCK)!=4 || !session) return 64;
    alarm(15);
    uint64_t t=now();
    if(!connect_pool()) return 67;
    int rc=68;
    while(now()-t<12000*MS) {
        struct tp_event e;
        int n=tp_pump(&pool,&e);
        if(n<0) { rc=69; break; }
        if(n && pool.authenticated && (e.kind==GPP_JOB || e.kind==GPP_TEMPLATE)) {
            if(!e.job.difficulty || !e.job.height) break;
            printf("authenticated job height=%u difficulty=%"PRIu64" elapsed_ms=%"PRIu64"\n",
                   e.job.height,e.job.difficulty,(uint64_t)((now()-t)/MS));
            rc=0;
            break;
        }
        struct pollfd fd={pool.fd,tp_events(&pool),0};
        if(!n && poll(&fd,1,50)<0 && errno!=EINTR) break;
    }
    tp_close(&pool);
    return rc;
}
#endif
int main(int argc,char **argv) {
#ifdef TUNED_PILOT
    if(argc==2 && !strcmp(argv[1],"pool-check")) return pool_check();
#endif
    if(argc==4 && !strcmp(argv[1],"verify")) return archive_verify(argv[2],argv[3]);
    if(argc==3 && !strcmp(argv[1],"audit")) return receipts_audit(argv[2]);
    if(argc!=2 || strcmp(argv[1],"run") || geteuid() || !private_dir(RUN) ||
       !private_dir(STORE)) return 64;
    struct statfs fs;
    struct rlimit zero={0,0};
    if(setrlimit(RLIMIT_CORE,&zero) || statfs(STORE,&fs) ||
       #ifdef TUNED_PILOT
       fs.f_type!=TMPFS_MAGIC
#else
       fs.f_type==TMPFS_MAGIC || (unsigned)fs.f_type==RAMFS_MAGIC
#endif
       ) return 64;
    umask(077);
    signal(SIGTERM,stop); signal(SIGINT,stop); signal(SIGPIPE,SIG_IGN);
    started=now();
    while(!allowed(RUN "permit")) {
        if(stopping || now()-started>2*1000*MS) return 65;
        usleep(20000);
    }
    if(unlink(RUN "permit") || !access(RUN "release",F_OK)) return 65;
    if(getrandom(&session,4,0)!=4 || !session) return 65;
    char path[160];
    snprintf(path,sizeof path,STORE "/tuned-%08x",session);
    ledger=pl_open(path,PL_MAX,true);
    if(!ledger || !pl_async(ledger) || !receipts_open(path,session)) return 66;
    if(!connect_pool() || !health()) return 67;
    while(!ready()) {
        if(stopping || now()-started>12000*MS || !health()) return 68;
        usleep(100000);
    }
    int rc=loop();
    uint64_t end=now();
    if(uart>=0) close(uart);
    unlink(RUN "health");
    tp_close(&pool);
    for(unsigned i=0;i<GP_PENDING;i++) if(pending[i].request) {
        mark("unknown",end,pending[i].job,pending[i].assignment,pending[i].proof,
             pending[i].request,pending[i].difficulty);
        mining_receipt(&pending[i],4);
        totals.unknown++;
    }
#ifdef PHASE_RUN
    bool receipts_closed=receipts_close(&totals);
    int ledger_error=pl_close(ledger);
    if(!receipts_closed || ledger_error) {
        mark("close_fault",end,0,0,0,0,(!receipts_closed?1u:0u)|(ledger_error?2u:0u));
        rc=80;
    }
#else
    if(!receipts_close(&totals) || pl_close(ledger)) rc=80;
#endif
    parser_changes(end);
    for(unsigned i=0;i<count;i++) {
        const struct item *v=&queue[(head+i)%CAP];
        mark("unsettled",end,v->origin.a.id,v->origin.j.assignment,v->id,0,rc);
    }
    if(!export_events(path,end)) rc=84;
#ifdef WORK_CAPTURE
    if(!work_export(path,session)) rc=85;
#endif
    char rates[192];
    snprintf(rates,sizeof rates,"%s.fields",path);
    FILE *raw=fopen(rates,"wex");
    if(!raw) return 81;
    for(unsigned i=0;i<rate_count;i++) {
        const struct result_sample *v=&rate_samples[i];
        if(fprintf(raw,"%"PRIu64" %u %u %u\n",v->read_ns,v->sequence,v->job,v->field)<0) return 81;
    }
    if(fflush(raw) || fsync(fileno(raw)) || fclose(raw)) return 81;
    strcat(path,".json");
    FILE *f=fopen(path,"wex");
    if(!f) return 81;
    int n=fprintf(f,"{\"algo_reply\":%u,\"rx_fault\":%u,\"rx_errno\":%u,\"control_word\":%u,\"rx_bytes\":%u,\"session\":%u,\"exit\":%d,\"signal\":%d,\"start_ns\":%"PRIu64
        ",\"first_dispatch_ns\":%"PRIu64",\"end_ns\":%"PRIu64",\"jobs\":%u,\"coalesced\":%u,"
        "\"frames\":%u,\"queue_peak\":%u,\"unprocessed\":%u,\"ack_writes\":%u,"
        "\"max_ack_write_ns\":%"PRIu64",\"verification_ns\":%"PRIu64",\"duplicates\":%u,"
        "\"after_replacement\":%u,\"unmatched\":%u,\"obsolete\":%u,\"sent\":%u,"
        "\"accepted\":%u,\"difficulty\":%"PRIu64",\"rejected_incl_stale\":%u,"
        "\"stale\":%u,\"unknown\":%u,\"statuses\":%u,\"max_status_gap_ns\":%"PRIu64
        ",\"crc_bad\":%"PRIu64",\"discarded_bytes\":%"PRIu64",\"partial\":%"PRIu64"}\n",
        algo_reply,rx_fault,rx_errno,control_word,rx_bytes,session,rc,stopping,started,issued?active:0,end,issued,coalesced,proofs,peak,count,acks,
        max_ack,verify_ns,duplicate,late,unmatched,obsolete,sent,totals.accepted,totals.accepted_work,
        totals.rejected,stale,totals.unknown,statuses,max_status,rx.crc_bad,rx.discarded,rx.partial);
    return n<0 || fflush(f) || fsync(fileno(f)) || fclose(f)?82:rc;
}
