def capture_before_reset(m):
    p=m/"async_runtime.c"
    s=p.read_text()
    h="static bool ready_once(void *context, bool *ready)"
    assert s.count(h)==1
    s=s.replace(h,"static bool collect(void *, uint8_t [ASYNC_RESULT_BYTES]);\n"+h)
    h="            if (!protected_reset(s,&window)) return false;"
    assert s.count(h)==1
    p.write_text(s.replace(h,'''            /* A latch may rise after the low poll that selected this rescue.
             * Keep the old RUN attribution until extraction completes. */
            struct gl_mcu *link=&s->engine.link;
            if (!run_fresh(s,&window)) return false;
            if (link->depth<GL_QUEUE && (read32(READY)&1u) &&
                gl_capture(link,true,collect,s)!=GL_OK) return stop_runtime(s,STOP_CAPTURE);
'''+h))
