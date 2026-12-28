/* The first service has no JOB, thermal sequence, or RUN authority. Take
 * safety readings while the host observes the arm marker and issues its
 * one authorized command. Never manufacture a successful mailbox read.
 * The first sequenced sample will be a fresh measurement on turn zero. */
static bool first_rail_clock(struct runtime_state *s)
{
    struct tc_cadence *c=&s->cadence;
    if (!tc_now(c)) return stop_runtime(s,STOP_SENSOR);
    if (c->witness_ms-c->origin_ms>=TC_PERIOD_MS ||
        c->tick-c->origin_tick>=TC_PERIOD_MS)
        return stop_runtime(s,STOP_RAIL);
    return true;
}

static bool first_rail(struct runtime_state *s)
{
    uint32_t until_sensor=1;
    while (!s->rail_valid) {
        if (!leases(s) || !first_rail_clock(s)) return false;
        if (!--until_sensor) {
            until_sensor=THERMAL_SAMPLE_INTERVAL-1;
            uint16_t bcd=sense_start_adc(S_FIRST);
            if (!bcd || !valid_bcd(bcd) || bcd>=0x1951u ||
                (s->thermal_hold && bcd>=0x1650u)) {
                (void)sense_invalid();
                s->thermal_hold=true;
                return stop_runtime(s,STOP_SENSOR);
            }
            s->thermal_hold=false;
            if (!first_rail_clock(s)) return sense_invalid();
            if (!sense_commit(S_FIRST,bcd)) return stop_runtime(s,STOP_SENSOR);
        }
        if (read32(UART_STATUS)&RX_READY) return stop_runtime(s,STOP_RX);
        if (!(s->idle_polls&63u) && !service_core_mailbox(s))
            return stop_runtime(s,STOP_RAIL);
        if (s->rail_valid) {
            unsigned mv=((unsigned)s->mailbox_word[1]<<8)|s->mailbox_word[0];
            if (mv!=1059u && mv!=1060u) return stop_runtime(s,STOP_RAIL);
            if (read32(UART_STATUS)&RX_READY) return stop_runtime(s,STOP_RX);
            return first_rail_clock(s);
        }
        if (!timer3_step(s)) return stop_runtime(s,STOP_TIMER);
        if (++s->idle_polls>=RAIL_GAP_TURNS) return stop_runtime(s,STOP_RAIL);
    }
    return stop_runtime(s,STOP_RAIL); /* no prevalidated startup */
}
