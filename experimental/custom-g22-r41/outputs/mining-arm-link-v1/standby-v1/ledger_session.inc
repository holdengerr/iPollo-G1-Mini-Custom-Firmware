/* Compiled in the private proof_ledger.c copy. Foreground is the only
 * index owner. The writer retains its descriptor and consumes copied rows. */
bool pl_session_idle(const struct pl_ledger *l)
{
    return !pl_failed(l) && l->writer && !l->writer->pending && !l->writer->done;
}

bool pl_retire_session(struct pl_ledger *l, unsigned first, uint32_t session)
{
    if (!session || !pl_session_idle(l) || first>l->count) return false;
    for (unsigned i=first;i<l->count;i++) {
        const struct pl_record *r=&l->entries[i].r;
        if (r->job.session!=session ||
            (r->release!=PL_READY && r->release!=PL_REVOKED)) return false;
    }
    for (unsigned i=first;i<l->count;i++) l->entries[i].r.release=PL_HISTORICAL;
    return true;
}
