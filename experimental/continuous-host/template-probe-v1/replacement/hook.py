def hook(s):
    h="    return SC_QUEUED;"
    assert s.count(h)==1
    return s.replace(h,'''    if (m.kind==GPP_TEMPLATE && !strcmp(m.id,"3")) {
        extern void renewal_admitted(const struct gpp_message *,uint64_t,bool);
        renewal_admitted(&m,s->current.assignment,clean);
    }
'''+h)
