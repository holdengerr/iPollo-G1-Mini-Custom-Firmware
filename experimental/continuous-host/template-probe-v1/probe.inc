/* Single worker, one measurement per trial. No retry or deadline change. */
static struct {
    uint64_t connection, assignment, sent, reply;
    unsigned outcome;
    bool overtaken;
} probe;
static bool probe_due(const struct scheduler *s,uint64_t t)
{
    return !probe.outcome && s->authenticated && s->connection &&
        s->current.pool==s->connection && s->current.assignment &&
        !s->template_pending && !s->waiting_job && !worker_draining() &&
        s->end_ms<w.end && t<s->end_ms && s->end_ms-t<=5000 &&
        s->end_ms-t>D_LEAD+w.r.ops.reply_ms;
}
static bool probe_write(const struct scheduler *s,int fd,uint64_t t)
{
    static const char msg[]="{\"jsonrpc\":\"2.0\",\"id\":\"3\",\"method\":\"getjobtemplate\",\"params\":null}\n";
    if (!probe_due(s,t)) return true;
    probe.connection=s->connection;
    probe.assignment=s->current.assignment;
    probe.sent=t;
    probe.outcome=1;
    ssize_t n=send(fd,msg,sizeof msg-1,MSG_NOSIGNAL|MSG_DONTWAIT);
    if (n!=(ssize_t)sizeof msg-1) {
        probe.outcome=2;
        return n<0 && (errno==EAGAIN || errno==EWOULDBLOCK);
    }
    return true;
}
void probe_push(void) { if (probe.outcome==1) probe.overtaken=true; }
int probe_receive(const struct scheduler *s,const struct gpp_message *m,uint64_t t)
{
    if (probe.outcome!=1 || probe.connection!=s->connection || t<probe.sent) return -1;
    const struct gp_job *job=&m->job;
    probe.reply=t;
    if (probe.overtaken || s->current.assignment!=probe.assignment) {
        probe.outcome=3;
        return job->height>s->current.height ? -1 : 0;
    }
    if (worker_draining() || t-probe.sent>=w.r.ops.reply_ms) {
        probe.outcome=6;
        return -1;
    }
    if (s->current.height==job->height && s->current.job_id==job->job_id &&
        s->current.difficulty==job->difficulty &&
        !memcmp(s->current.header,job->header,sizeof job->header)) {
        probe.outcome=4;
        return job->job_id && m->clean_present && !m->clean ? 0 : -1;
    }
    probe.outcome=5;
    return 1;
}

static void probe_save(void)
{
    if (!probe.outcome) return;
    int fd=openat(w.dir,"template.v1",O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600);
    if(fd<0) return;
    if(dprintf(fd,"G1T1 %u %llu %llu %llu %llu %u\n",w.session,
        (unsigned long long)probe.connection,(unsigned long long)probe.assignment,
        (unsigned long long)probe.sent,(unsigned long long)probe.reply,probe.outcome)>0)
        (void)fsync(fd);
    close(fd);
}
