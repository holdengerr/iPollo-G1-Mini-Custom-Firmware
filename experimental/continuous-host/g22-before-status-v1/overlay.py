"""Stage a result before status only when no occupied slot can be ACKed."""
def reserve(m):
    p=m/"arbitrate.inc"
    s=p.read_text()
    hook="            if (!build_status(s))"
    assert s.count(hook)==1
    p.write_text(s.replace(hook,"""            /* At least two queued results and no completed send. Offer an old
             * result before byte zero of a retaining status. Never postpone
             * a READY capture or wait here for ACK after a complete send. */
            if (e->link.job>=x->work.id && e->link.depth>=2) {
                bool sent=false;
                for (unsigned i=0;i<GL_QUEUE;++i) {
                    const struct gl_slot *q=&e->link.queue[i];
                    if (q->id && q->attempts) sent=true;
                }
                if (!sent) {
                    /* Preserve the display check before giving TX to a result.
                     * build_status samples again after the result completes. */
                    if (!valid_bcd(sensor0())) return stop_runtime(s,STOP_SENSOR);
                    return true;
                }
            }
"""+hook))
