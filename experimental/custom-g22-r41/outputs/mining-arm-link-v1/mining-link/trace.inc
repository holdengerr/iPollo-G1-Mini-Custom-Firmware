/* One worker, one pinned session. No disk writes or allocation in RX.
 * Keep exact CRC-bearing frames so obs_read can replay compressed runs,
 * event gaps and partial snapshots. Times are host callback times only. */
enum { TRACE_ROWS=4096 };
struct trace_row { uint64_t ns; uint8_t wire[OBS_BYTES]; };
_Static_assert(sizeof(struct trace_row)==64,"trace layout");
static struct {
    struct trace_row row[TRACE_ROWS];
    uint64_t seen,gaps,last;
    uint32_t session;
} trace;

static bool record_observation(void *ctx,const struct obs_report *r) {
    struct engine *e=ctx;
    if (!e || !r || r->n>OBS_RUN_MAX || e->owner.pid!=getpid() ||
        e->owner.tripped || trace.seen==UINT64_MAX) return false;
    uint32_t id=e->host.monitor.session;
    if (!id || id!=e->device.image.id || (trace.session && trace.session!=id)) return false;
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t) || t.tv_sec<0) return false;
    uint64_t ns=(uint64_t)t.tv_sec*1000000000u+t.tv_nsec;
    if (!ns || ns<trace.last) return false;
    struct trace_row *row=&trace.row[trace.seen%TRACE_ROWS];
    row->ns=ns;
    memcpy(row->wire,e->host.accepted_trace,OBS_BYTES);
    trace.session=id;
    trace.last=ns;
    ++trace.seen;
    if (r->censor || r->first_missing) ++trace.gaps;
    return true;
}

/* Called only after owner_finish. One ASCII header, then oldest to newest
 * little-endian uint64 ns and 56 original bytes. Missing end or unexpected
 * length means incomplete. Overwritten reports are not upstream loss. */
bool board_trace_close(const struct engine *e) {
    if (!e || !e->ledger_path || !e->device.image.id ||
        (trace.session && trace.session!=e->device.image.id)) return false;
    char path[512];
    int n=snprintf(path,sizeof path,"%s.obs",e->ledger_path);
    if (n<=0 || (size_t)n>=sizeof path) return false;
    int fd=open(path,O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW|O_WRONLY,0600);
    if (fd<0) return false;
    FILE *out=fdopen(fd,"wb");
    if (!out) { close(fd); return false; }
    uint64_t lost=trace.seen>TRACE_ROWS?trace.seen-TRACE_ROWS:0;
    bool ok=fprintf(out,"G1OBS2 session=%u seen=%" PRIu64 " overwritten=%" PRIu64
                    " censored_reports=%" PRIu64 "\n",e->device.image.id,trace.seen,lost,trace.gaps)>0;
    for (uint64_t i=lost;ok && i<trace.seen;i++)
        ok=fwrite(&trace.row[i%TRACE_ROWS],sizeof(struct trace_row),1,out)==1;
    ok=ok && fputs("END\n",out)>=0 && !fflush(out) && !fsync(fd);
    return !fclose(out) && ok;
}
