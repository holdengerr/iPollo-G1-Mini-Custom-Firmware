#define _GNU_SOURCE
#include "control.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>

static const struct sockaddr_un addr={.sun_family=AF_UNIX,.sun_path=G1_CONTROL_PATH};
static bool same_user(int fd) {
    struct ucred u;
    socklen_t len=sizeof u;
    return !getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&u,&len) && len==sizeof u && u.uid==geteuid();
}
static bool decimal(const char **str,uint64_t *out) {
    const char *s=*str;
    if (*s<'1'||*s>'9') return false;
    uint64_t value=0;
    while (*s>='0' && *s<='9') {
        unsigned n=*s++-'0';
        if (value>(UINT64_MAX-n)/10) return false;
        value=value*10+n;
    }
    *out=value;
    *str=s;
    return true;
}
static bool parse(const char *s,enum intent *op,uint64_t *epoch,uint64_t *transition) {
    if (!strcmp(s,"stop")) { *op=STOP; return true; }
    if (!strncmp(s,"start ",6)) { *op=START; s+=6; }
    else if (!strncmp(s,"restart ",8)) { *op=RESTART; s+=8; }
    else return false;
    return decimal(&s,epoch) && *s++==' ' && decimal(&s,transition) && !*s;
}

enum { REPLY_SIZE=2048 };
#ifdef G1_CLIENT
#include <poll.h>
#include <time.h>
int main(int argc,char **argv) {
    char msg[96],reply[REPLY_SIZE];
    enum intent op;
    uint64_t e,t;
    if (argc==2) {
        if (strcmp(argv[1],"status") && strcmp(argv[1],"recovery") && strcmp(argv[1],"stop")) return 2;
        strcpy(msg,argv[1]);
    } else if (argc==5) {
        int count=snprintf(msg,sizeof msg,"%s %s %s",argv[1],argv[2],argv[3]);
        if (count<=0 || count>=(int)sizeof msg || !parse(msg,&op,&e,&t) || op==STOP ||
            (strcmp(argv[1],"start") && strcmp(argv[1],"restart"))) return 2;
        const char *until=argv[4];
        uint64_t expiry;
        if (!decimal(&until,&expiry) || *until) return 2;
        struct timespec ts;
        if (clock_gettime(CLOCK_BOOTTIME,&ts)) return 3;
        uint64_t issued=(uint64_t)ts.tv_sec*1000+ts.tv_nsec/1000000;
        int added=snprintf(msg+count,sizeof msg-count," %" PRIu64 " %" PRIu64,expiry,issued);
        if (added<1 || (size_t)added>=sizeof msg-count) return 2;
    } else return 2;
    int fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if (fd<0 || connect(fd,(const struct sockaddr *)&addr,sizeof addr) || !same_user(fd) ||
        send(fd,msg,strlen(msg),MSG_NOSIGNAL)!=(ssize_t)strlen(msg)) return 3;
    struct pollfd p={.fd=fd,.events=POLLIN};
    if (poll(&p,1,1000)<=0) return 3;
    ssize_t n=recv(fd,reply,sizeof reply,MSG_TRUNC);
    if (n<=0 || n>=(ssize_t)sizeof reply || memchr(reply,0,n)) return 3;
    reply[n]=0;
    if (strncmp(reply,"{\"ok\":true,",11)) return 4;
    return puts(reply)<0;
}
#else
static const char *const names[]={"unknown","stopping","rundown","standby",
    "spinup","initializing","connecting","mining","fault"};
static const char reply_format[]=
        "{\"ok\":%s,\"message\":\"%s\",\"epoch\":\"%" PRIu64 "\","
        "\"transition\":\"%" PRIu64 "\",\"phase\":\"%s\",\"fresh\":%s,"
        "\"mcu_session\":\"%" PRIu32 "\",\"last_started_job\":\"%" PRIu32 "\","
        "\"expires\":\"%" PRIu64 "\",\"remaining_ms\":%u,\"fault\":%d,\"restart_pending\":%s,\"delivery\":%s,\"last_delivery\":%s,\"last_startup\":%s}";
static bool startup_json(char *dst,size_t cap,const struct startup_history *s) {
    int n;
    if (!s->session) n=snprintf(dst,cap,"null");
    else n=snprintf(dst,cap,
        "{\"epoch\":\"%" PRIu64 "\",\"transition\":\"%" PRIu64 "\",\"session\":\"%" PRIu32 "\""
        ",\"publication_ms\":\"%" PRIu64 "\",\"sent_ms\":\"%" PRIu64 "\",\"floor_ms\":\"%" PRIu64 "\""
        ",\"arm_ms\":\"%" PRIu64 "\",\"first_ms\":\"%" PRIu64 "\",\"selected_ms\":\"%" PRIu64 "\""
        ",\"deferred_turns\":\"%" PRIu32 "\",\"ready\":%s"
        ",\"image_words\":\"%" PRIu64 "\",\"write_span_ms\":\"%" PRIu64 "\""
        ",\"prime_seq\":\"%" PRIu32 "\",\"ready_seq\":\"%" PRIu32 "\""
        ",\"prime_begin_ns\":\"%" PRIu64 "\",\"ready_end_ns\":\"%" PRIu64 "\""
        ",\"attempted\":%s,\"written\":%s,\"sensor_ready\":%s,\"worker_begun\":%s}",
        s->epoch,s->transition,s->session,s->publication,s->sent,s->floor_ms,
        s->arm,s->first,s->selected,s->deferred,s->ready?"true":"false",
        s->image_words,s->write_span_ms,
        s->prime_seq,s->ready_seq,s->prime_begin_ns,s->ready_end_ns,
        s->attempted?"true":"false",s->written?"true":"false",
        s->sensor_ready?"true":"false",s->worker_begun?"true":"false");
    return n>0 && (size_t)n<cap;
}
static bool summary_json(char *dst,size_t cap,const struct delivery_summary *v) {
    if (!v || !v->session) { strcpy(dst,"null"); return true; }
    int n=snprintf(dst,cap,
        "{\"epoch\":\"%" PRIu64 "\""
        ",\"transition\":\"%" PRIu64 "\""
        ",\"session\":\"%" PRIu32 "\""
        ",\"rows\":\"%" PRIu32 "\""
        ",\"unexamined\":\"%" PRIu32 "\""
        ",\"queued\":\"%" PRIu32 "\""
        ",\"acks\":\"%" PRIu64 "\""
        ",\"ack_attempts\":\"%" PRIu64 "\""
        ",\"submissions\":\"%" PRIu64 "\""
        ",\"accepted\":\"%" PRIu32 "\""
        ",\"accepted_work\":\"%" PRIu64 "\""
        ",\"rejected\":\"%" PRIu32 "\""
        ",\"unknown\":\"%" PRIu32 "\""
        ",\"suppressed\":\"%" PRIu64 "\""
        ",\"canceled_submits\":\"%" PRIu64 "\""
        ",\"ack_inflight\":%s"
        ",\"ack_unwritten\":%s"
        ",\"ack_uncertain\":%s" "}",
        v->epoch,
        v->transition,
        v->session,
        v->rows,
        v->unexamined,
        v->queued,
        v->acks,
        v->ack_attempts,
        v->submissions,
        v->accepted,
        v->accepted_work,
        v->rejected,
        v->unknown,
        v->suppressed,
        v->canceled_submits,
        v->ack_inflight?"true":"false",
        v->ack_unwritten?"true":"false",
        v->ack_uncertain?"true":"false");
    return n>0 && (size_t)n<cap;
}
static bool recovery_json(char *dst,size_t cap,const struct delivery_summary *v) {
    if (!v || !v->session) return cap>=5 && snprintf(dst,cap,"null")==4;
    const struct recovery_summary *r=&v->recovery;
    int n=snprintf(dst,cap,
        "{\"epoch\":\"%" PRIu64 "\",\"transition\":\"%" PRIu64 "\",\"session\":\"%" PRIu32
        "\",\"observed\":%u,\"paired\":%u,\"superseded\":%u,\"interrupted\":%u,"
        "\"pending\":%s,\"gap\":%s,\"displaced\":%u,\"conflicts\":%u,"
        "\"accepted\":%u,\"accepted_difficulty\":\"%" PRIu64 "\",\"rejected\":%u,\"stale\":%u,"
        "\"job\":%u,\"sequence\":%u,\"turn\":%u,\"last_extract_turn\":%u,\"last_extract_id\":%u}",
        v->epoch,v->transition,v->session,r->observed,r->paired,r->superseded,r->interrupted,
        r->pending?"true":"false",r->gap?"true":"false",r->displaced,r->conflicts,
        r->accepted,r->accepted_difficulty,r->rejected,r->stale,
        r->job,r->sequence,r->turn,r->last_extract_turn,r->last_extract_id);
    return n>0 && (size_t)n<cap;
}
static int recovery_reply(char *dst,size_t cap,const struct delivery_summary *current,
                          const struct delivery_summary *previous) {
    char live[768],last[768];
    if (!recovery_json(live,sizeof live,current) || !recovery_json(last,sizeof last,previous)) return -1;
    int n=snprintf(dst,cap,"{\"ok\":true,\"recovery\":%s,\"last_recovery\":%s}",live,last);
    return n>0 && (size_t)n<cap?n:-1;
}
static void serve(int fd,char *msg,struct owner *o,uint64_t now,uint64_t budget) {
    struct power *p=&o->power;
    bool recovery=!strcmp(msg,"recovery");
    bool status=recovery || !strcmp(msg,"status"), ok=status;
    uint64_t epoch=p->epoch,transition=0;
    enum intent op;
    bool exact_stop=!strcmp(msg,"stop"),timely=false;
    if (!status && strcmp(msg,"stop")) {
        char *suffix=strrchr(msg,' ');
        if (suffix) {
            *suffix=0;
            const char *stamp=suffix+1;
            uint64_t issued;
            timely=decimal(&stamp,&issued) && !*stamp && issued<=now && now-issued<500;
        }
    }
    if (timely) {
        char *end=strrchr(msg,' ');
        if (!end) return;
        *end=0;
        const char *limit=end+1;
        uint64_t expiry;
        timely=decimal(&limit,&expiry) && !*limit && now<expiry && expiry<=p->valid_until;
    }
    if (!status && parse(msg,&op,&epoch,&transition) &&
        (op==STOP ? exact_stop : (timely && budget && budget<=UINT64_MAX-now && p->observed>p->entered)))
        ok=owner_request(o,epoch,transition,op,now,op==STOP?0:now+budget);
    now=o->clock_ms(o->context);
    bool fresh=p->observed>p->entered && now>=p->last && now<p->valid_until &&
        (!p->deadline || now<p->deadline) && p->state!=FAULT;
    uint64_t expiry=p->valid_until;
    if (p->deadline && p->deadline<expiry) expiry=p->deadline;
    unsigned remaining=fresh?(unsigned)(expiry-now):0;
    bool confirmed=fresh && p->state==MINING && o->reactor && o->last_started_job;
    char reply[REPLY_SIZE],live[768],last[768],history[672];
    struct delivery_summary v;
    if (recovery) {
        int size=recovery_reply(reply,sizeof reply,confirmed && delivery_live(o,&v)?&v:NULL,
                                &o->last_delivery);
        if (size>0) (void)send(fd,reply,size,MSG_NOSIGNAL);
        return;
    }
    if (!summary_json(live,sizeof live,confirmed && delivery_live(o,&v)?&v:NULL) ||
        !summary_json(last,sizeof last,&o->last_delivery) ||
        !startup_json(history,sizeof history,&o->last_startup)) return;
    int len=snprintf(reply,sizeof reply,reply_format,
        ok?"true":"false",status?"Policy snapshot":ok?"Intent recorded":"Request refused",
        p->epoch,p->transition,names[p->state],fresh?"true":"false",
        confirmed?o->mcu_session:0,confirmed?o->last_started_job:0,
        expiry,remaining,(int)p->fault,p->restart?"true":"false",live,last,history);
    if (len>0 && len<(int)sizeof reply) (void)send(fd,reply,len,MSG_NOSIGNAL);
}
bool control_open(struct control *c) {
    *c=(struct control){.listener=-1,.peer=-1};
    char path[sizeof addr.sun_path];
    strcpy(path,addr.sun_path);
    char *slash=strrchr(path,'/');
    if (!slash || path[0]!='/') return false;
    *slash=0;
    struct stat st;
    if (lstat(path,&st) || !S_ISDIR(st.st_mode) || st.st_uid!=geteuid() ||
        (st.st_mode&0777)!=0700) return false;
    int fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if (fd<0) return false;
    if (bind(fd,(const struct sockaddr *)&addr,sizeof addr) ||
        lstat(addr.sun_path,&st) || !S_ISSOCK(st.st_mode) || st.st_uid!=geteuid()) {
        close(fd);
        return false;
    }
    c->listener=fd; c->dev=st.st_dev; c->ino=st.st_ino; c->pid=getpid();
    if (listen(fd,8)) {
        control_close(c);
        return false;
    }
    return true;
}
bool control_boot(struct control *c,struct owner *o,const char *path,
                  void (*revoke)(void *),uint64_t (*clock_ms)(void *),void *ctx,
                  struct stop_channel channel) {
    if (!c || !o || c->pid || o->pid) return false;
    *c=(struct control){.listener=-1,.peer=-1};
    o->dir=o->file=o->marker=-1;
    if (!path || !clock_ms || !revoke || !channel.stop_and_cool ||
        !channel.observe || !channel.trip_and_cool) return false;
    uint64_t start=clock_ms(ctx);
    if (!start || !owner_open_protected(o,path,start,revoke,clock_ms,ctx,channel))
        return false;
    /* The stop deadline began before journal recovery and listener setup.
     * Opening control must not buy a new interval or count as idle evidence. */
    bool listening=control_open(c);
    uint64_t now=clock_ms(ctx);
    if (listening && o->power.state==STOPPING && !o->tripped &&
        now>=o->power.last && now<o->power.deadline) {
        o->power.last=now;
        return true;
    }
    owner_trip(o);
    control_close(c);
    (void)owner_close(o);
    return false;
}
enum control_result control_poll(struct control *c,struct owner *o,uint64_t budget) {
    if (!c || !o || c->listener<0 || c->pid!=getpid() || o->pid!=getpid() || o->file<0) return CONTROL_ERROR;
    uint64_t now=o->clock_ms(o->context);
    if (o->pending && (o->power.state==STOPPING || o->power.state==RUNDOWN || o->power.state==FAULT))
        (void)o->collect_pending(o->pending);
    if (c->peer<0) {
        c->peer=accept4(c->listener,NULL,NULL,SOCK_NONBLOCK|SOCK_CLOEXEC);
        if (c->peer<0) {
            if (errno==EAGAIN || errno==EWOULDBLOCK) return CONTROL_CLEAR;
            return errno==EINTR ? CONTROL_BUSY : CONTROL_ERROR;
        }
        now=o->clock_ms(o->context);
        if (now>UINT64_MAX-100) {
            close(c->peer);
            c->peer=-1;
            return CONTROL_ERROR;
        }
        c->expires=now+100;
        if (!same_user(c->peer)) goto done;
    }
    {
        char msg[96];
        ssize_t n=recv(c->peer,msg,sizeof msg,MSG_TRUNC);
        now=o->clock_ms(o->context);
        if (n<0 && errno==EINTR) return CONTROL_BUSY;
        if (n<0 && (errno==EAGAIN || errno==EWOULDBLOCK) && now<c->expires) return CONTROL_BUSY;
        if (n<0 && errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=ECONNRESET) {
            close(c->peer);
            c->peer=-1;
            return CONTROL_ERROR;
        }
        if (n>0 && n<(ssize_t)sizeof msg && !memchr(msg,0,n)) {
            msg[n]=0;
            if (now<c->expires || !strcmp(msg,"stop")) serve(c->peer,msg,o,now,budget);
        }
    }
done:
    close(c->peer);
    c->peer=-1;
    return CONTROL_BUSY;
}
void control_close(struct control *c) {
    if (c->peer>=0) close(c->peer);
    if (c->listener>=0) {
        struct stat st;
        if (c->pid==getpid() && !lstat(addr.sun_path,&st) && S_ISSOCK(st.st_mode) &&
            st.st_dev==c->dev && st.st_ino==c->ino) (void)unlink(addr.sun_path);
        close(c->listener);
    }
    c->peer=c->listener=-1;
}
#endif
