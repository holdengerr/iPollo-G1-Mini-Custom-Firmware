/* Only used by the direct worker, whose on_frame accepts RX_STATUS.
 * A completed rejected sideband stays in the failed receiver's buffer. */
static bool second_status(const struct receiver *r)
{
    if (!r->failed || !r->a4 || !r->pending || r->used!=8 || r->size!=8)
        return false;
    const uint8_t *b=r->bytes;
    if (b[0]!=0xff || b[1]!=0x55 || b[2]!=3 || b[3] ||
        gl_crc(b+2,4)!=((unsigned)b[6]<<8|b[7])) return false;
    for (unsigned i=4;i<6;i++)
        if ((b[i]>>4)>9 || (b[i]&15)>9) return false;
    return true;
}

static bool extra_status_line(char *line,size_t size,bool stopped)
{
    const struct receiver *r=&w.h.serial;
    if (host_rx.refused!=1 || host_rx.rejected ||
        host_rx.kind[RX_STATUS]!=host_rx.kind[RX_START]+1) return false;
    if (!w.session || r->session!=w.session || !second_status(r) ||
        r->now<r->deadline || r->now-r->deadline>=r->gap) return false;
    int n=snprintf(line,size,"G1SF1 %u %u %u %llu\n",
        w.session,(unsigned)stopped,r->pending,(unsigned long long)(r->now-r->deadline));
    return n>0 && (size_t)n<size;
}

static bool status_fault(bool stopped)
{
    const struct sv *s=&w.r.gate.supervisor;
    char line[128];
    if (s->fault==SV_DEADLINE && s->phase==SV_HOLD && w.session && s->launch &&
        s->stop_floor>=s->launch && s->stop_floor-s->launch>=3000) {
        int len=snprintf(line,sizeof line,"G1SD1 %u %u %llu %llu %llu\n",
            w.session,(unsigned)stopped,(unsigned long long)s->launch,
            (unsigned long long)s->stop_floor,(unsigned long long)s->end);
        if (len<=0 || (size_t)len>=sizeof line) return false;
    } else if (!extra_status_line(line,sizeof line,stopped)) return false;
    size_t n=strlen(line);
    int fd=openat(w.dir,"status-fault.v1",O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600);
    if (fd<0) return false;
    bool ok=write(fd,line,n)==(ssize_t)n && !fsync(fd);
    return !close(fd) && ok && !fsync(w.dir);
}
