/* One outstanding append. The worker never touches the indexes, the host,
 * the per-job deadline or the serial and submission descriptors. Linux
 * SOCK_SEQPACKET copies the complete request before client-side return. */
struct append_request {
    unsigned seq;
    uint8_t row[PL_ROW];
};
struct writer {
    int fd, client, server;
    unsigned capacity;
    pthread_t thread;
    /* Foreground access only below this point. */
    bool pending, done, parked;
    struct pl_record record;
    struct locations loc;
    uint32_t next_tail;
};

static void *persist(void *ctx)
{
    struct writer *w=ctx;
    struct append_request req;
    for (;;) {
        ssize_t n=recv(w->server,&req,sizeof req,0);
        if (n<0 && errno==EINTR) continue;
        if (n!=sizeof req || !req.seq || req.seq>PL_MAX) break;
        off_t offset=PL_HEADER+(req.seq-1)*PL_ROW;
        struct stat st;
        struct pl_ledger target={.fd=w->fd,.limit=w->capacity};
        bool ok=fstat(w->fd,&st)==0 && st.st_nlink==1 && st.st_size==offset &&
            pwrite(w->fd,req.row,PL_ROW,offset)==PL_ROW &&
            publish(&target,req.seq,get(req.row+508));
        uint32_t reply=ok ? req.seq : 0;
        if (send(w->server,&reply,sizeof reply,MSG_NOSIGNAL)!=sizeof reply || !ok) break;
    }
    shutdown(w->server,SHUT_RDWR);
    return NULL;
}

bool pl_async(struct pl_ledger *l)
{
    if (!l || l->failed || l->writer) return false;
    struct writer *w=calloc(1,sizeof *w);
    if (!w) return false;
    int fds[2];
    if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,fds)) {
        free(w);
        return false;
    }
    w->client=fds[0];
    w->server=fds[1];
    w->fd=l->fd;
    w->capacity=l->limit;
    if (pthread_create(&w->thread,NULL,persist,w)) {
        close(w->client);
        close(w->server);
        free(w);
        return false;
    }
    l->writer=w;
    return true;
}

static bool start_write(struct pl_ledger *l,const struct pl_record *r,struct locations loc)
{
    struct writer *w=l->writer;
    struct append_request req={.seq=l->count+1};
    encode(req.row,r,req.seq,l->tail);
    if (send(w->client,&req,sizeof req,MSG_NOSIGNAL|MSG_DONTWAIT)!=sizeof req) return false;
    w->record=*r;
    w->loc=loc;
    w->next_tail=get(req.row+508);
    w->pending=true;
    return true;
}

bool pl_inflight(const struct pl_ledger *l)
{
    return l && l->writer && (l->writer->pending || l->writer->parked);
}

bool pl_parked(const struct pl_ledger *l)
{
    return l && l->writer && l->writer->parked;
}

int pl_wait_fd(const struct pl_ledger *l)
{
    const struct writer *w=l ? l->writer : NULL;
    return w && w->pending && !w->done ? w->client : -1;
}

int pl_collect(struct pl_ledger *l)
{
    if (pl_failed(l)) return GL_ERROR;
    int fd=pl_wait_fd(l);
    if (fd<0) return GL_OK;
    uint32_t seq=0;
    ssize_t n=recv(fd,&seq,sizeof seq,MSG_DONTWAIT);
    if (n<0 && (errno==EINTR || errno==EAGAIN || errno==EWOULDBLOCK)) return GL_IDLE;
    if (n!=sizeof seq || seq!=l->count+1) {
        l->failed=true;
        return GL_ERROR;
    }
    l->writer->done=true;
    return GL_OK;
}

static enum gl_verdict finish_write(struct pl_ledger *l,bool revoked)
{
    struct writer *w=l->writer;
    w->record.release=revoked ? PL_REVOKED : PL_READY;
    remember(l,&w->record,w->loc,w->next_tail);
    w->pending=w->done=false;
    return w->record.verdict;
}

void pl_revoke(struct pl_ledger *l)
{
    if (pl_parked(l)) {
        l->entries[l->count-1].r.release=PL_REVOKED;
        l->writer->parked=false;
    } else if (l->writer && l->writer->done) (void)finish_write(l,true);
}

static bool stop_writer(struct pl_ledger *l)
{
    struct writer *w=l->writer;
    shutdown(w->client,SHUT_RDWR);
    if (pthread_join(w->thread,NULL)) return false;
    close(w->client);
    close(w->server);
    free(w);
    return true;
}
