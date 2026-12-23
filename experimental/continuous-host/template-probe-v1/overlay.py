"""Source transformations for the integrated direct host. No file writes."""

def edit(source, before, after):
    if source.count(before) != 1:
        raise ValueError("source mismatch")
    return source.replace(before, after)


def transform(worker, sched, parser, probe):

    h="static bool pending_end("
    s=edit(worker,h,probe+"\n"+h)
    h="        if (!worker_progress(&w.sch,t)) return false;"
    s=edit(s,"    (void)depth_save();","    (void)depth_save();\n    probe_save();")
    s=edit(s,h,h+"""
        if (probe_due(&w.sch,t) && !pending_end(l) &&
            !probe_write(&w.sch,w.pool,t)) return false;""")
    body=edit(parser,'!strcmp(m->id,"2")','!strcmp(m->id,"2") || !strcmp(m->id,"3")')
    new=edit(sched,'    case GPP_TEMPLATE:',"""    case GPP_TEMPLATE:
        if (!strcmp(m.id,"3")) {
            extern int probe_receive(const struct scheduler *,const struct gpp_message *,uint64_t);
            int rc=probe_receive(s,&m,now);
            if (rc<0) return disconnect_bad(s);
            if (!rc) return SC_OLD_TEMPLATE;
            break;
        }""")
    new=edit(new,"    case GPP_JOB:", """    case GPP_JOB:
        { extern void probe_push(void); probe_push(); }""")
    return s, new, body
