static struct {
    uint64_t assignment;
    unsigned semantics, cutoff, rows, accepted, open;
} replacement;

void renewal_admitted(const struct gpp_message *m,uint64_t assignment,bool clean)
{
    const struct credit_log *l=&w.log;
    if (l->failed || !l->rows || l->count>l->capacity || l->count>128) return;
    replacement.assignment=assignment;
    replacement.semantics=!m->clean_present?0u:m->clean?2u:1u;
    replacement.cutoff=clean;
    replacement.rows=l->count;
    for (unsigned i=0;i<l->count;i++) {
        const struct credit_row *r=l->rows+i;
        if (r->request.pool!=probe.connection || r->request.assignment!=probe.assignment) continue;
        replacement.accepted+=r->state==CR_ACCEPT;
        replacement.open+=r->state==CR_OPEN;
    }
}

static void replacement_save(void)
{
    if (!replacement.assignment) return;
    int fd=openat(w.dir,"replacement.v1",O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600);
    if (fd<0) return;
    if (dprintf(fd,"G1R1 %u %llu %llu %llu %u %u %u %u %u\n",w.session,
        (unsigned long long)probe.connection,(unsigned long long)probe.assignment,
        (unsigned long long)replacement.assignment,replacement.semantics,
        replacement.cutoff,replacement.rows,replacement.accepted,replacement.open)>0)
        (void)fsync(fd);
    close(fd);
}
