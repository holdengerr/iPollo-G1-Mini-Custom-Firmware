/* Additional elapsed trigger for the existing sensor path. An early poll
 * restarts the same 65,535-call backstop. No stale sample may be replaced. */
static bool thermal_ok(void *context)
{
    struct runtime_state *s=context;
    struct tc_cadence *c=&s->cadence;
    if (!tc_now(c)) return stop_runtime(s,STOP_SENSOR);
    const uint64_t at=c->witness_ms;
    const uint32_t tick=c->tick;
    bool query=s->query.request!=s->query.finished && s->sample_seq==s->export_seq;
    bool elapsed=s->sample_seq && (tick-c->sample_tick>=TC_PERIOD_MS ||
                                    at-c->sampled_ms>=TC_PERIOD_MS);
    if (s->sample_seq!=s->export_seq && s->engine.turn-s->sample_turn>=1024u)
        return stop_runtime(s,STOP_SENSOR);
    if (++s->thermal_counter!=1u && s->thermal_counter!=THERMAL_SAMPLE_INTERVAL && !elapsed && !query)
        return !s->thermal_hold;
    if (s->sample_seq!=s->export_seq || s->sample_seq==UINT32_MAX)
        return stop_runtime(s,STOP_SENSOR);
    s->thermal_counter=1;
    uint16_t value=sense_start_adc(S_ACTIVE);
    if (!value || !valid_bcd(value) || value>=0x1951u || !tc_now(c)) {
        (void)sense_invalid();
        s->thermal_hold=true;
        return stop_runtime(s,STOP_SENSOR);
    }
    if (value<0x1650u) s->thermal_hold=false;
    if (s->thermal_hold || !sense_commit(S_ACTIVE,value)) {
        (void)sense_invalid();
        return stop_runtime(s,STOP_SENSOR);
    }
    c->sampled_ms=at;
    c->sample_tick=tick;
    s->query.echo=query ? s->query.request : 0;
    ++s->sample_seq;
    s->sample_bcd=value;
    s->sample_turn=s->engine.turn;
    return !s->thermal_hold;
}
