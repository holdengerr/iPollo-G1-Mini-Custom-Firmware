/* One loop sample per eligible time check. Counts are not milliseconds. */
static struct {
    unsigned windows, calls, flags;
    uint64_t first, last, assignment;
} opportunity;

static bool probe_step(const struct pl_ledger *l,uint64_t t)
{
    const struct scheduler *s=&w.sch;
    if (probe.outcome || !s->authenticated || !s->connection ||
        s->current.pool!=s->connection || !s->current.assignment ||
        worker_draining() || s->end_ms>=w.end || t>=s->end_ms ||
        s->end_ms-t>5000 || s->end_ms-t<=D_LEAD+w.r.ops.reply_ms)
        return true;
    if (!opportunity.calls) opportunity.first=t;
    if (s->current.assignment!=opportunity.assignment) {
        opportunity.assignment=s->current.assignment;
        ++opportunity.windows;
    }
    opportunity.last=t;
    if (opportunity.calls<UINT32_MAX) ++opportunity.calls;
    unsigned mask=(s->template_pending?1u:0u)|(s->waiting_job?2u:0u);
    if (pending_end(l)) {
        mask|=4u;
        if (w.r.gate.query.issued!=w.r.gate.query.received) mask|=8u;
        if (w.prepared || w.r.gate.serial.core_active || w.r.gate.serial.core_due) mask|=16u;
        for (unsigned i=0;i<GP_PENDING;i++)
            if (w.h.pool.pending[i].request) mask|=32u;
        if (w.r.used || w.r.line_by) mask|=64u;
    }
    opportunity.flags|=mask;
    return mask || probe_write(s,w.pool,t);
}
static void opportunity_save(void)
{
    int fd=openat(w.dir,"opportunity.v1",O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600);
    if (fd<0) return;
    if (dprintf(fd,"G1O1 %u %u %u %u %llu %llu %llu %u\n",w.session,
        opportunity.windows,opportunity.calls,opportunity.flags,
        (unsigned long long)opportunity.first,(unsigned long long)opportunity.last,
        (unsigned long long)opportunity.assignment,probe.outcome)>0)
        (void)fsync(fd);
    close(fd);
}
