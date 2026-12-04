#include "firmware.h"

enum {
    STATUS = G1_UART_HOST + 0x14u,
    RX_READY = 1u,
    TX_READY = 0x40u,
    REPORT = 0x4f000208u
};

#ifndef SOURCE_A4_POLL_LIMIT
#define SOURCE_A4_POLL_LIMIT 0x4000000u
#endif

void source_async_enter(void);

static bool match_a4(void)
{
    const uint32_t first = 0x000255ffu;
    const uint32_t last = 0xbcc9a4a4u;
    uint32_t remaining = SOURCE_A4_POLL_LIMIT;
    for (unsigned i = 0; i < 8; ++i) {
        while ((mcu_read32(STATUS) & RX_READY) == 0) {
            if (--remaining == 0)
                return false;
        }
        uint32_t expected = i < 4 ? first : last;
        if ((uint8_t)mcu_read32(G1_UART_HOST) != (uint8_t)(expected >> (8u * (i & 3u))))
            return false;
    }
    return (mcu_read32(STATUS) & RX_READY) == 0;
}

static bool acknowledge_a4(void)
{
    const uint32_t first = 0x000355ffu;
    const uint32_t last = 0x08bfa4a4u;
    uint32_t remaining = SOURCE_A4_POLL_LIMIT;
    while ((mcu_read32(STATUS) & TX_READY) == 0) {
        if (--remaining == 0)
            return false;
    }
    for (unsigned i = 0; i < 8; ++i) {
        uint32_t word = i < 4 ? first : last;
        mcu_write32(G1_UART_HOST, (uint8_t)(word >> (8u * (i & 3u))));
    }
    return true;
}

void source_async_handoff(void)
{
    if (!match_a4() || !acknowledge_a4()) {
        mcu_write32(REPORT, 0x674c1202u);
        return;
    }
    mcu_write32(REPORT, 0x4db5e101u);
    g1_reset_asic_gates();
    g1_init_asic_banks();
    g1_configure_asic_mode(1);
    mcu_write32(REPORT, 0x4db5e102u);
    source_async_enter();
}
