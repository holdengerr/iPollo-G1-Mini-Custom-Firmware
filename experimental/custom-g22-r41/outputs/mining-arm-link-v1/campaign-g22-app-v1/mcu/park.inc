/* Terminal-only ADC observation. Never service a command, transmit, reset,
 * re-enable clocks or grant work. Return immediately to the existing park
 * on any missing qualification. Reaching this code says nothing about load. */
static void sense_park(struct runtime_state *s)
{
    unsigned why=s->engine.stop;
    struct tc_cadence *c=&s->cadence;
    if ((why!=STOP_HOST && why!=STOP_LIMIT) || s->core.phase!=ASYNC_FAULT ||
        s->trip.intent!=(0x4dfb0000u|why) || s->trip.returned!=(0x4dfc0000u|why) ||
        !s->sample_seq || s->thermal_hold || !c->reference || !tc_now(c)) return;
    uint64_t start=c->witness_ms,previous=start;
    uint32_t tick=c->tick;
    unsigned count=0;
    for (uint32_t polls=0;polls<0x2000000u;polls++) {
        if (!tc_now(c) || c->witness_ms-start>=6000 || c->tick-tick>=6000) return;
        if (count && c->witness_ms-previous<100) continue;
        previous=c->witness_ms;
        uint16_t bcd=sense_start_adc(S_PARK);
        if (!tc_now(c) || c->witness_ms-start>=6000 || c->tick-tick>=6000 ||
            !sense_commit(S_PARK,bcd)) {
            (void)sense_invalid();
            return;
        }
        if (++count==60) return;
    }
}
