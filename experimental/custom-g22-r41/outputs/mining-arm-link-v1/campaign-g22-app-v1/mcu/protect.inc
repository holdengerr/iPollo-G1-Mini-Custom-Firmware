/* Foreground only. MIE is masked. No new peripheral access before the inherited
 * pair of clock-control writes. Intent and returned are local RAM witnesses. */
static bool stop_runtime(struct runtime_state *s, enum stop_code why)
{
    struct engine *e = &s->engine;
    if (!e->stop) {
        e->stop = (uint8_t)why;
        s->core.phase = ASYNC_FAULT;
        s->trip.turn = e->turn;
        s->trip.depth = e->link.depth;
        s->trip.intent = 0x4dfb0000u | (uint32_t)why;
#ifndef ASYNC_HOSTED
        __asm__ volatile("fence iorw,iorw" ::: "memory");
#endif
        gate_clocks();
#ifndef ASYNC_HOSTED
        __asm__ volatile("fence iorw,iorw" ::: "memory");
#endif
        s->trip.returned = 0x4dfc0000u | (uint32_t)why;
        observe(s, E_STOP, e->link.job, why);
        uint32_t word = 0x4dfa0000u | (uint32_t)why;
        if (why == STOP_WATCHDOG) word = 0x4dd7fffdu;
        if (why == STOP_TIMER) word = s->timer3_saw_low_after_ack ? 0x4dd4fffdu : 0x4dd4fffcu;
        if (why == STOP_ENDPOINT) word = 0x4dcffffeu;
        write32(RESULT_SLOT, word);
    }
    return false;
}

static bool leases(struct runtime_state *s)
{
    struct engine *e = &s->engine;
    if (e->stop) return false;
    if (e->turn >= MAX_TURNS-s->idle_polls) return stop_runtime(s, STOP_LIMIT);
    if (e->turn - e->latest_rail >= RAIL_GAP_TURNS) return stop_runtime(s, STOP_RAIL);
    if (e->turn - e->latest_host >= HOST_GAP_TURNS-(e->latest_host ? 0u : s->idle_polls)) return stop_runtime(s, STOP_HOST);
    if (e->rx.used && e->turn - e->latest_byte >= RX_GAP_TURNS)
        return stop_runtime(s, STOP_RX);
    return true;
}

static bool launch_permit(struct runtime_state *s)
{
    if (!leases(s)) return false;
    return s->rail_valid || stop_runtime(s, STOP_RAIL);
}

/* Same foreground turn throughout a reset sequence. Boundaries are the three
 * inherited checkpoints. No bootstrap service path can consume this request. */
static bool rescue_checkpoint(struct runtime_state *s,const struct run_window *w)
{
    if (!run_fresh(s,w)) return false;
    if (!service_core_mailbox(s)) return stop_runtime(s, STOP_RAIL);
    return run_fresh(s,w);
}
enum {
    G1_REG_ASIC_RESET_RMW = 0x400000a0u, G1_REG_ASIC_RESET_SEQUENCE = 0x400000a4u,
    G1_REG_ASIC_CLOCK_PRIMARY_GATE = 0x40000100u, G1_REG_ASIC_CLOCK_SECONDARY_GATE = 0x40000118u
};
void g1_spin_delay(uint32_t count);
static bool protected_reset(struct runtime_state *s,const struct run_window *w)
{
    if (!run_fresh(s,w)) return false;

    write32(G1_REG_ASIC_CLOCK_PRIMARY_GATE, 0x10000);
    write32(G1_REG_ASIC_CLOCK_SECONDARY_GATE, 0x10000);
    g1_spin_delay(10000);
    if (!rescue_checkpoint(s,w)) return false;
    write32(G1_REG_ASIC_RESET_RMW, read32(G1_REG_ASIC_RESET_RMW) & ~UINT32_C(0x40));
    write32(G1_REG_ASIC_RESET_SEQUENCE, 0);
    g1_spin_delay(100);
    if (!rescue_checkpoint(s,w)) return false;
    write32(G1_REG_ASIC_RESET_RMW, read32(G1_REG_ASIC_RESET_RMW) | UINT32_C(0x40));
    write32(G1_REG_ASIC_RESET_SEQUENCE, 0x0000ffff);                         /* 0x2293c, omitted from C view */
    write32(G1_REG_ASIC_RESET_SEQUENCE, UINT32_MAX);
    g1_spin_delay(10000);
    if (!rescue_checkpoint(s,w)) return false;
    return true;
}
