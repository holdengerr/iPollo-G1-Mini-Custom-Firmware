/* One direct worker per process. Observe the floor in force at the
 * supervisor input tick, including when a thermal frame is in the same batch. */
struct launch_age_row {
    uint64_t status_ms, start_ms, floor_ms;
    uint32_t job, selected;
};
static struct {
    unsigned count;
    bool invalid;
    struct launch_age_row row[240];
} launch_age;

static void age_note(enum rx_kind kind)
{
    if (launch_age.invalid || (kind!=RX_STATUS && kind!=RX_START)) return;
    const struct receiver *r=&w.h.serial;
    const struct tg *g=&w.r.gate;
    if (kind==RX_STATUS) {
        if (launch_age.count>=240 || !r->pending ||
            (launch_age.count && !launch_age.row[launch_age.count-1].start_ms)) {
            launch_age.invalid=true;
            return;
        }
        launch_age.row[launch_age.count++]=(struct launch_age_row){
            .job=r->pending,.status_ms=r->now,.selected=g->selected,.floor_ms=g->floor};
        return;
    }
    if (!launch_age.count) { launch_age.invalid=true; return; }
    struct launch_age_row *a=&launch_age.row[launch_age.count-1];
    if (a->start_ms || r->last_started!=a->job || r->now<a->status_ms ||
        g->selected!=a->selected || g->floor!=a->floor_ms) launch_age.invalid=true;
    else a->start_ms=r->now;
}

static bool age_save(void)
{
    if (!w.session || !launch_age.count) return false;
    int fd=openat(w.dir,"launch-age.v1",O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600);
    if (fd<0) return false;
    FILE *f=fdopen(fd,"w");
    if (!f) { close(fd); return false; }
    bool ok=fprintf(f,"G1LA1 %u %u %u\n",w.session,launch_age.count,(unsigned)launch_age.invalid)>0;
    for (unsigned i=0;ok && i<launch_age.count;i++) {
        const struct launch_age_row *a=&launch_age.row[i];
        ok=fprintf(f,"%u %u %llu %llu %llu\n",a->job,a->selected,
            (unsigned long long)a->floor_ms,(unsigned long long)a->status_ms,
            (unsigned long long)a->start_ms)>0;
    }
    ok=ok && fflush(f)==0 && !fsync(fd);
    return !fclose(f) && ok && !fsync(w.dir);
}
