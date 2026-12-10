
bool probe_match_request(void);
bool probe_reply(void);

enum {
    PROBE_ENTRY = 0x6ac41001u,
    PROBE_TIMER_READY = 0x6ac41002u,
    PROBE_RX_ACCEPTED = 0x6ac41003u,
    PROBE_TX_STORES = 0x6ac41004u,
    PROBE_COMPLETE = 0x6ac41005u,
    PROBE_NO_TIMER = 0x6ac41f01u,
    PROBE_NO_RX = 0x6ac41f02u,
    PROBE_NO_TX_READY = 0x6ac41f03u
};

/* Software bounds are deliberately not assigned physical time units. */
#define PROBE_TICK_POLL_LIMIT 0x01000000u

void full_boot_main(void)
{
    witness(PROBE_ENTRY);
    init_primary_uart();
    init_timer0();
    uint32_t start_tick = mcu_read32(0x3de4u);
    bool timer_ready = false;
    for (uint32_t i = 0; i < PROBE_TICK_POLL_LIMIT; ++i) {
        if ((uint32_t)(mcu_read32(0x3de4u) - start_tick) >= 3u) {
            timer_ready = true;
            break;
        }
    }
    uint32_t terminal = PROBE_NO_TIMER;
    if (timer_ready) {
        witness(PROBE_TIMER_READY);
        if (!probe_match_request()) {
            terminal = PROBE_NO_RX;
        } else {
            witness(PROBE_RX_ACCEPTED);
            if (!probe_reply()) {
                terminal = PROBE_NO_TX_READY;
            } else {
                witness(PROBE_TX_STORES);
                terminal = PROBE_COMPLETE;
            }
        }
    }
    __asm__ volatile("csrci mstatus, 8\n csrw mie, zero" ::: "memory");
    witness(terminal);
}
