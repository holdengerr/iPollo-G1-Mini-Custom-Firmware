#include "firmware.h"

enum {
    STATUS = G1_UART_HOST + 0x14u,
    RX_READY = 1u,
    TX_READY = 0x40u,
    REPORT = 0x4f000208u,
    MAILBOX_DATA0 = 0x4f000260u, MAILBOX_DATA1 = 0x4f000264u,
    MAILBOX_COMMAND = 0x4f000268u, CORE_READ_COMMAND = 0xc0018b02u
};

#ifndef SOURCE_A4_POLL_LIMIT
#define SOURCE_A4_POLL_LIMIT 0x4000000u
#endif
#ifndef SOURCE_A4_MAILBOX_POLL_MASK
#define SOURCE_A4_MAILBOX_POLL_MASK 63u
#endif

void source_async_enter(void);

#ifdef SOURCE_A4_HOSTED
bool source_host_regulator_read(uint8_t address, uint8_t command,
                                uint8_t bytes[2], unsigned count);
#else
uint8_t g1_regulator_read(uint8_t address, uint8_t command, uint32_t data,
                          uint8_t count);
#endif

/* The Linux core guard requests c0:8b before it sends A4. Service only that
 * exact request while the source front end waits for its first UART byte. */
void source_service_core_mailbox(void)
{
    if (mcu_read32(MAILBOX_COMMAND) != CORE_READ_COMMAND) return;
    uint8_t bytes[2] = {0, 0};
#ifdef SOURCE_A4_HOSTED
    const bool ok = source_host_regulator_read(0xc0u, 0x8bu, bytes, 2u);
#else
    const bool ok = g1_regulator_read(0xc0u, 0x8bu,
                                       (uint32_t)(uintptr_t)bytes, 2u) == 1u;
#endif
    const uint32_t data = ok ? ((uint32_t)bytes[0] << 24) |
                               ((uint32_t)bytes[1] << 16) : 0u;
    mcu_write32(MAILBOX_DATA0, data);
    mcu_write32(MAILBOX_DATA1, 0u);
    mcu_write32(MAILBOX_COMMAND, 0u);
}

/* This wait is used only by the bank initializer, after regulator programming
 * and A4. It keeps servicing the exact core request while Timer0 advances;
 * the generic bootstrap/regulator waits remain untouched. */
void source_asic_wait_timer0_ticks(uint16_t count)
{
    const uint32_t target = mcu_read32(0x3de4u) + count;
    uint32_t remaining = 0x4000000u;
    while (mcu_read32(0x3de4u) < target) {
        source_service_core_mailbox();
        if (--remaining == 0u) {
            mcu_write32(REPORT, 0x4643ff02u);
            for (;;) {}
        }
    }
    source_service_core_mailbox();
}

static bool match_a4(void)
{
    const uint32_t first = 0x000255ffu;
    const uint32_t last = 0xbcc9a4a4u;
    uint32_t remaining = SOURCE_A4_POLL_LIMIT;
    uint32_t polls = 0;
    for (unsigned i = 0; i < 8; ++i) {
        while ((mcu_read32(STATUS) & RX_READY) == 0) {
            if ((++polls & SOURCE_A4_MAILBOX_POLL_MASK) == 0u)
                source_service_core_mailbox();
            /* The host's guarded monitor collects two pre-A4 samples before
             * sending the first byte. Do not spend the frame budget during
             * that externally bounded passive wait. Once a frame begins,
             * every missing later byte still has a finite returning-poll cap. */
            if (i != 0u && --remaining == 0)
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
        source_service_core_mailbox();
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
    source_service_core_mailbox();
    g1_reset_asic_gates();
    source_service_core_mailbox();
    g1_init_asic_banks();
    source_service_core_mailbox();
    g1_configure_asic_mode(1);
    source_service_core_mailbox();
    mcu_write32(REPORT, 0x4db5e102u);
    source_async_enter();
}
