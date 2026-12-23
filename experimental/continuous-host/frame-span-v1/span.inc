/* Parser input ticks only. No clock or I/O calls during reception. */
static struct {
    unsigned count;
    bool invalid;
    struct frame_span { uint64_t first, last; uint32_t job, phase; } rows[480];
} frame_spans;

static void span_note(enum rx_kind kind)
{
    if (kind!=RX_STATUS && kind!=RX_START) return;
    const struct receiver *r=&w.h.serial;
    unsigned i=frame_spans.count;
    unsigned phase=kind==RX_START;
    uint32_t job=phase?r->last_started:r->pending;
    if (frame_spans.invalid || i>=480 || !job || phase!=(i%2) ||
        r->began>r->now || (i && frame_spans.rows[i-1].last>r->began) ||
        (i && job!=frame_spans.rows[i-1].job+(!phase))) {
        frame_spans.invalid=true;
        return;
    }
    frame_spans.rows[i]=(struct frame_span){r->began,r->now,job,phase};
    ++frame_spans.count;
}

static bool span_save(void)
{
    if (!w.session || !frame_spans.count || frame_spans.invalid) return false;
    int fd=openat(w.dir,"frame-span.v1",O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600);
    if (fd<0) return false;
    FILE *f=fdopen(fd,"w");
    if (!f) { close(fd); return false; }
    bool ok=fprintf(f,"G1FS1 %u %u\n",w.session,frame_spans.count)>0;
    for (unsigned i=0;ok && i<frame_spans.count;i++) {
        const struct frame_span *a=&frame_spans.rows[i];
        ok=fprintf(f,"%u %u %llu %llu\n",a->job,a->phase,
            (unsigned long long)a->first,(unsigned long long)a->last)>0;
    }
    ok=ok && !fflush(f) && !fsync(fd);
    return !fclose(f) && ok && !fsync(w.dir);
}
