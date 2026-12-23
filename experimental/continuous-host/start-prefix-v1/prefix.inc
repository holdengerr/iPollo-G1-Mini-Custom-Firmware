/* Post-stop only. Never advance the receiver or persist serial bytes. */
static bool start_prefix(bool stopped)
{
    const struct receiver *r=&w.h.serial;
    if (!w.session || r->session!=w.session || !r->a4 || !r->pending ||
        r->pending!=r->issued || r->pending!=r->last_started+1 ||
        r->used>sizeof r->bytes || host_rx.rejected ||
        host_rx.kind[RX_STATUS]!=host_rx.kind[RX_START]+1) return false;
    const struct rx_launch *l=&r->launches[r->pending%AD_JOBS];
    if (l->job!=r->pending || l->confirmed || !l->cutoff || l->cutoff>l->job)
        return false;
    uint8_t expected[GL_META];
    gl_write(expected,GL_STARTED,0,w.session,l->job,l->cutoff,NULL);
    /* 0 empty, 1 common header only, 2 STARTED prefix, 3 other. */
    unsigned kind=0;
    if (r->used) {
        kind=3;
        if (r->used<GL_META && r->size==GL_META &&
            !memcmp(expected,r->bytes,r->used)) kind=r->used<3?1:2;
    }
    char line[128];
    int n=snprintf(line,sizeof line,"G1SP1 %u %u %u %u %u %u %u %u\n",
        w.session,(unsigned)stopped,l->job,l->cutoff,r->last_started,
        (unsigned)r->used,kind,(unsigned)r->failed);
    if (n<=0 || (size_t)n>=sizeof line) return false;
    int fd=openat(w.dir,"start-prefix.v1",O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600);
    if (fd<0) return false;
    bool ok=write(fd,line,(size_t)n)==n && !fsync(fd);
    return !close(fd) && ok && !fsync(w.dir);
}
