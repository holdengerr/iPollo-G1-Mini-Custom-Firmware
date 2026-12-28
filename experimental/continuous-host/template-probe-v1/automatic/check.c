#define main worker_main
#include "worker.c"
#undef main
#include <assert.h>

static int notice(const char *id,char digit,uint64_t now)
{
    char head[477],line[768];
    memset(head,digit,476); head[476]=0;
    int n=snprintf(line,sizeof line,"{%s{\"height\":101,\"difficulty\":1,\"job_id\":%u,\"pre_pow\":\"%s\"}}",
        id,digit-'a'+1,head);
    struct gpp_message p;
    assert(gpp_parse(line,n,&p));
    int rc=sc_line(&w.sch,1,line,n,now,(uint8_t[8]){1},NULL);
    if (rc==SC_QUEUED) assert(cr_job(&w.log,&w.sch.current,&p));
    return rc;
}
int main(void)
{
    struct pl_ledger *l=pl_open("renew.ledger",128,true);
    assert(l);
    const char *push="\"method\":\"job\",\"params\":";
    const char *reply="\"id\":\"3\",\"result\":";
    for (int k=0;k<6;k++) {
        memset(&w,0,sizeof w);
        memset(&ending,0,sizeof ending);
        memset(&probe,0,sizeof probe);
        w.end=60000;
        w.r.ops.reply_ms=800;
        w.r.credits=&w.log;
        w.log.rows=w.rows;
        w.log.capacity=128;
        assert(nh_open(&w.h,l,81,1,20000,record,&w));
        assert(sc_init(&w.sch,&w.h,5100,0) && sc_begin(&w.sch,1));
        w.sch.authenticated=true;
        assert(notice(push,'a',100)==SC_QUEUED);
        w.sch.waiting_job=false;
        if(k==5){assert(notice(reply,'b',110)==SC_ERROR);continue;}
        int f[2];
        assert(!socketpair(AF_UNIX,SOCK_STREAM,0,f));
        assert(!probe_due(&w.sch,199) && !probe_due(&w.sch,2600));
        w.pool=f[0];
        memset(&opportunity,0,sizeof opportunity);
        w.sch.template_pending=true;
        assert(probe_step(l,200) && !probe.outcome);
        w.sch.template_pending=false;
        w.r.gate.query.issued=1;
        assert(probe_step(l,201) && !probe.outcome);
        w.r.gate.query.received=1;
        w.prepared=true;
        assert(probe_step(l,202) && !probe.outcome);
        w.prepared=false;
        w.h.pool.pending[0].request=1000;
        assert(probe_step(l,203) && !probe.outcome);
        w.h.pool.pending[0].request=0;
        w.r.used=14;
        assert(probe_step(l,204) && !probe.outcome);
        w.r.used=0;
        assert(probe_step(l,205) && probe.outcome==1);
        assert(opportunity.flags==125 && opportunity.windows==1 && opportunity.calls==6);
        assert(probe_step(l,206) && opportunity.calls==6);
        assert(!probe_due(&w.sch,201));
        char data[128]={0};
        assert(read(f[1],data,127)>0 && strstr(data,"\"id\":\"3\""));
        close(f[0]); close(f[1]);
        if(k==1) assert(notice(push,'c',250)==SC_QUEUED);
        if(k==4){assert(notice("\"id\":\"2\",\"result\":",'b',300)==SC_ERROR);continue;}
        int rc=notice(reply,k==2?'a':'b',k==3?1005:300);
        if(k==2 || k==3){assert(rc==SC_ERROR && !w.h.pool.pool);continue;}
        if(rc!=(k==0?SC_QUEUED:SC_OLD_TEMPLATE)) fprintf(stderr,"Assertion k=%d rc=%d outcome=%u failed=%d\n",k,rc,probe.outcome,w.h.failed);
        assert(rc==(k==0?SC_QUEUED:SC_OLD_TEMPLATE));
        assert(w.sch.end_ms==(k==0?5400:k==1?5350:5200));
        assert(w.log.assignment_count==(k<2?2:1));
        sc_end(&w.sch);
    }
    return pl_close(l);
}
