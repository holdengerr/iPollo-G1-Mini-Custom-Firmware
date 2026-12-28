/* Parser input ticks only. No clock or I/O calls during reception. */
static struct {
    unsigned count;
    bool invalid;
    struct result_span { uint64_t first, last; uint32_t job, proof, path, depth; } rows[480];
} result_spans;

static uint32_t result_word(const uint8_t *p)
{
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}

struct result_before { uint32_t count, repeated, deferred; };

static void result_note(enum rx_kind kind,const uint8_t *p,size_t n,struct result_before b)
{
    if (kind!=RX_RESULT) return;
    const struct receiver *r=&w.h.serial;
    unsigned i=result_spans.count;
    const struct native_host *h=&w.h;
    unsigned code=0;
    if (h->count==b.count+1 && h->repeated==b.repeated && h->deferred==b.deferred) code=1;
    if (h->count==b.count && b.count && h->repeated==b.repeated+1 && h->deferred==b.deferred) code=2;
    if (h->count==b.count && b.count==GL_QUEUE && h->repeated==b.repeated && h->deferred==b.deferred+1) code=3;
    if (!code || h->count>GL_QUEUE || result_spans.invalid || i>=480 || n!=GL_META+GL_RESULT ||
        r->began>r->now || (i && result_spans.rows[i-1].last>r->began)) {
        result_spans.invalid=true;
        return;
    }
    result_spans.rows[i]=(struct result_span){
        r->began,r->now,result_word(p+8),result_word(p+12),code,h->count};
    ++result_spans.count;
}

static bool result_save(void)
{
    if (!w.session || !result_spans.count || result_spans.invalid) return false;
    int fd=openat(w.dir,"result-path.v1",O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600);
    if (fd<0) return false;
    FILE *f=fdopen(fd,"w");
    if (!f) { close(fd); return false; }
    bool ok=fprintf(f,"G1RP1 %u %u\n",w.session,result_spans.count)>0;
    for (unsigned i=0;ok && i<result_spans.count;i++) {
        const struct result_span *a=&result_spans.rows[i];
        ok=fprintf(f,"%u %u %u %u %llu %llu\n",a->job,a->proof,a->path,a->depth,
            (unsigned long long)a->first,(unsigned long long)a->last)>0;
    }
    ok=ok && !fflush(f) && !fsync(fd);
    return !fclose(f) && ok && !fsync(w.dir);
}
