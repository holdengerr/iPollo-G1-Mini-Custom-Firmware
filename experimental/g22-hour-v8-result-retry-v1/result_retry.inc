/*
 * Keep the built frame after the original send callback successfully returns.
 * A retry must not reread READY/proof registers, restage work or change the CRC.
 */
static bool send_result(void *context, const uint8_t frame[ASYNC_RESULT_BYTES])
{
    struct runtime_state *s = context;
    if (!send_bytes(frame, ASYNC_RESULT_BYTES)) return false;
    for (unsigned i = 0; i < ASYNC_RESULT_BYTES; ++i)
        s->retained_result[i] = frame[i];
    s->retry_timer_anchor = s->timer3_events;
    s->retry_wait_turns = 0;
    s->retry_sent = false;
    return true;
}

enum result_retry_status {
    RESULT_RETRY_WAIT = 0,
    RESULT_RETRY_NO_ACK = 1,
    RESULT_RETRY_NO_PACING = 2,
    RESULT_RETRY_SEND_FAILED = 3,
    RESULT_RETRY_THERMAL_HOLD = 4,
};

enum {
    RESULT_RETRY_TIMER_EVENTS = 2u,
    RESULT_RETRY_MAX_TURNS_PER_WINDOW = 0x40000u,
    RESULT_RETRY_TERMINAL = 0x4def0000u,
};

/* The foreground RX drain and its exact ACK acceptance precede this call.
 * Serviced Timer3 events already require a pending-low edge and a spin gap.
 * The independent turn cap terminates even if no further events arrive.
 */
__attribute__((noinline))
static enum result_retry_status retry_pending(struct runtime_state *s)
{
    if (s->core.phase != ASYNC_ACK_PENDING) return RESULT_RETRY_WAIT;
    if (s->thermal_hold) return RESULT_RETRY_THERMAL_HOLD;
    ++s->retry_wait_turns;
    if ((unsigned)s->timer3_events - s->retry_timer_anchor < RESULT_RETRY_TIMER_EVENTS)
        return s->retry_wait_turns < RESULT_RETRY_MAX_TURNS_PER_WINDOW ?
               RESULT_RETRY_WAIT : RESULT_RETRY_NO_PACING;
    if (s->retry_sent) return RESULT_RETRY_NO_ACK;
    if (!send_bytes(s->retained_result, ASYNC_RESULT_BYTES)) return RESULT_RETRY_SEND_FAILED;
    s->retry_timer_anchor = s->timer3_events;
    s->retry_wait_turns = 0;
    s->retry_sent = true;
    return RESULT_RETRY_WAIT;
}

/* This is the existing safety gate action followed by the familiar park.
 * The terminal witness is written before the gate call for fault attribution.
 */
__attribute__((noinline, noreturn))
static void stop_retry(struct runtime_state *s, enum result_retry_status reason)
{
    s->core.phase = ASYNC_FAULT;
    write32(RESULT_SLOT, RESULT_RETRY_TERMINAL | ((uint32_t)reason << 8) | s->core.generation);
    gate_clocks();
    for (;;) __asm__ volatile("" : : : "memory");
}
