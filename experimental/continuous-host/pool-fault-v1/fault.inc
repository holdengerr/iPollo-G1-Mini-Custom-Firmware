/* Diagnostic only, after the worker has stopped processing input and the
 * scheduler has disconnected. Never dereference the closed ledger. */
static bool pool_fault(bool stopped)
{
    const struct gp_pool *p=&w.h.pool;
    const struct credit_log *l=&w.log;
    unsigned by_state[CR_STALE+1]={0};
    uint64_t work=0;
    if (!w.session || w.r.credits!=l || l->rows!=w.rows ||
        l->capacity!=sizeof w.rows/sizeof *w.rows || l->count>l->capacity)
        return false;
    for (unsigned i=0;i<l->count;i++) {
        const struct credit_row *row=&l->rows[i];
        if (row->state<CR_OPEN || row->state>CR_STALE) return false;
        ++by_state[row->state];
        if (row->state==CR_ACCEPT) {
            if (!row->request.difficulty || row->request.difficulty>UINT32_MAX) return false;
            work+=row->request.difficulty;
        }
    }
    bool reconciled=!l->failed && !p->pool && p->accepted==by_state[CR_ACCEPT] &&
        p->accepted_work==work && p->rejected==by_state[CR_STALE]+by_state[CR_REJECT] &&
        p->unknown==by_state[CR_OPEN]+by_state[CR_SHORT] &&
        w.r.stats.submits==l->count-by_state[CR_SHORT];
    char line[192];
    int n=snprintf(line,sizeof line,"G1PF1 %u %u %u %u %u %u %llu %u %u %u %u %u\n",
        w.session,(unsigned)stopped,(unsigned)w.r.fault,(unsigned)reconciled,
        l->count,by_state[CR_ACCEPT],(unsigned long long)work,
        by_state[CR_STALE],by_state[CR_REJECT],by_state[CR_OPEN],by_state[CR_SHORT],
        p->unknown);
    if (n<=0 || (size_t)n>=sizeof line) return false;
    int fd=openat(w.dir,"pool-fault.v1",O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600);
    if (fd<0) return false;
    bool ok=write(fd,line,(size_t)n)==n && !fsync(fd);
    return !close(fd) && ok && !fsync(w.dir);
}
