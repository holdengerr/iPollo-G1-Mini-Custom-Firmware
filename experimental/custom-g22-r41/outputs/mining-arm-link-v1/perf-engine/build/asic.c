#include "firmware.h"
void source_asic_wait_timer0_ticks(uint16_t count);
void source_service_core_mailbox(void);

/* The literal values and repeated writes come from the ordered Mini-G22
 * instruction trace. direct_regs.h describes the CPU address layout. */


/* Mini-G22 ram:00022958. The repeated writes and their ordering are observable. */
void g1_init_asic_banks(void)
{
    mcu_write32(G1_REG_ASIC_BANK_SETUP, 3u);

    for (uint32_t bank = 0; bank < G1_ASIC_BANK_COUNT; ++bank) {
        mcu_write32(g1_bank_b_addr(bank, 0x004u), 0x010b0001u);
        mcu_write32(g1_bank_a_addr(bank, 0x850u), 0x00004444u);
        source_asic_wait_timer0_ticks(10u);
        mcu_write32(g1_bank_a_addr(bank, 0x800u), 0x00000780u);
        mcu_write32(g1_bank_a_addr(bank, 0xb38u), 0x00006000u);

        mcu_write32(g1_bank_a_addr(bank, 0x80cu), 0x03060c18u);
        mcu_write32(g1_bank_a_addr(bank, 0x810u), 0x03060c18u);
        mcu_write32(g1_bank_a_addr(bank, 0x814u), 0x03060c18u);
        mcu_write32(g1_bank_a_addr(bank, 0x818u), 0x03060c18u);
        mcu_write32(g1_bank_a_addr(bank, 0x81cu), 0x03060c18u);
        mcu_write32(g1_bank_a_addr(bank, 0x80cu), 0x03060c18u);
        mcu_write32(g1_bank_a_addr(bank, 0x820u), 0x03060c18u);
        mcu_write32(g1_bank_a_addr(bank, 0x824u), 0x03060c18u);
        mcu_write32(g1_bank_a_addr(bank, 0x828u), 0x060c1830u);
        mcu_write32(g1_bank_a_addr(bank, 0x830u), 0x060c1830u);
        mcu_write32(g1_bank_a_addr(bank, 0x838u), 0x060c1830u);
        mcu_write32(g1_bank_a_addr(bank, 0x840u), 0x060c1830u);
        mcu_write32(g1_bank_a_addr(bank, 0x848u), 0x00003061u);
        mcu_write32(g1_bank_a_addr(bank, 0x84cu), 0x00003061u);
        source_service_core_mailbox();

        mcu_write32(g1_bank_a_addr(bank, 0x010u), 0x00002020u);
        mcu_write32(g1_bank_a_addr(bank, 0x014u), 0x00041400u);
        mcu_write32(g1_bank_a_addr(bank, 0x02cu), 0x08298828u);
        mcu_write32(g1_bank_a_addr(bank, 0x324u), 0u);
        mcu_write32(g1_bank_a_addr(bank, 0x32cu), 0x00000028u);
        mcu_write32(g1_bank_a_addr(bank, 0x948u), 0x07801e00u);
        mcu_write32(g1_bank_a_addr(bank, 0x94cu), 0x07801e00u);
        mcu_write32(g1_bank_a_addr(bank, 0x950u), 0x07801e00u);
        mcu_write32(g1_bank_a_addr(bank, 0x954u), 0x07801e00u);
        source_service_core_mailbox();
        mcu_write32(g1_bank_a_addr(bank, 0xaa0u), 0u);
        mcu_write32(g1_bank_a_addr(bank, 0xaa4u), 0u);
        mcu_write32(g1_bank_a_addr(bank, 0xaa8u), 0u);
        mcu_write32(g1_bank_a_addr(bank, 0xaacu), 0u);
        mcu_write32(g1_bank_a_addr(bank, 0xad0u), 0x01008040u);
        mcu_write32(g1_bank_a_addr(bank, 0xad4u), 0x00000040u);
        mcu_write32(g1_bank_a_addr(bank, 0xad0u), 0x0365b2d9u);
        mcu_write32(g1_bank_a_addr(bank, 0xad4u), 0x000000d9u);
        source_service_core_mailbox();

        mcu_write32(g1_bank_a_addr(bank, 0x304u), 0x0000fffcu);
        mcu_write32(g1_bank_a_addr(bank, 0x308u), 0u);
        mcu_write32(g1_bank_a_addr(bank, 0x300u), 0u);
        g1_spin_delay(100u);
        mcu_write32(g1_bank_a_addr(bank, 0x300u), 1u);
        source_asic_wait_timer0_ticks(10u);
        mcu_write32(g1_bank_a_addr(bank, 0x008u), 1u);
        source_asic_wait_timer0_ticks(10u);
        mcu_write32(g1_bank_a_addr(bank, 0x25cu), 0x00000141u);
        mcu_write32(g1_bank_a_addr(bank, 0x800u), 0u);
        mcu_write32(g1_bank_a_addr(bank, 0x804u), 0x00100000u);
        mcu_write32(g1_bank_a_addr(bank, 0x304u), 0x0000fffcu);
        mcu_write32(g1_bank_a_addr(bank, 0x308u), 0u);
        mcu_write32(g1_bank_a_addr(bank, 0x300u), 0u);
        mcu_write32(g1_bank_a_addr(bank, 0x300u), 1u);
        mcu_write32(g1_bank_a_addr(bank, 0x008u), 4u);
    }

    for (uint32_t bank = 0; bank < G1_ASIC_BANK_COUNT; ++bank) {
        mcu_write32(g1_bank_b_addr(bank, 0x004u), 0u);
        mcu_write32(g1_bank_b_addr(bank, 0x008u), 0x28040a0au);
        mcu_write32(g1_bank_b_addr(bank, 0x058u), 0x00600060u);
        source_service_core_mailbox();
    }
}

/* Mini-G22 ram:00022f40. Firmware distinguishes zero from any nonzero mode. */
void g1_configure_asic_mode(uint8_t mode)
{
    const bool nonzero_mode = mode != 0;

    mcu_write32(G1_REG_CONTROLLER_TAG, 0x00000f00u);
    mcu_write32(G1_REG_CORE_MODE_34, 0x059682f0u);
    mcu_write32(G1_REG_CORE_MODE_14, 1000u);
    mcu_write32(G1_REG_CORE_MODE_80, G1_CORE_PROOF_WORDS);
    mcu_write32(G1_REG_CORE_MODE_B0, 0u);

    mcu_write32(G1_REG_CORE_MODE_18, nonzero_mode ? 8u : 7u);
    mcu_write32(G1_REG_CORE_MODE_1C, nonzero_mode ? 25u : 30u);
    mcu_write32(G1_REG_CORE_MODE_0C, nonzero_mode);
    mcu_write32(G1_REG_CORE_MODE_10, nonzero_mode);
    mcu_write32(G1_REG_CORE_MODE_20, nonzero_mode ? 0x00100000u : 0x00080000u);

    /* Four distinct store instructions at ram:0002305a/5e/62/66. */
    mcu_write32(G1_REG_CORE_READY, 0u);
    mcu_write32(G1_REG_CORE_READY, 0u);
    mcu_write32(G1_REG_CORE_READY, 0u);
    mcu_write32(G1_REG_CORE_READY, 0u);
}

/* 0x22770. Only the byte-load order changes with the last parameter. */
void g1_store_asic_input_word(uint32_t destination, uint32_t source, bool reverse_bytes)
{
    uint32_t word = 0;
    for (uint32_t byte = 0; byte < 4u; ++byte) {
        const uint32_t offset = reverse_bytes ? 3u - byte : byte;
        word = (word << 8) | mcu_read8(source + offset);
    }
    mcu_write32(destination, word);
}

/* 0x22406..0x2250e, the ordered 64-store body of 0x2232c. The caller
 * owns optional hardware rebuild, watchdog baselines and the run strobe. */
void g1_stage_asic_work_words(void)
{
    g1_store_asic_input_word(G1_REG_CORE_JOB_META_90, 0x3f2au, false);
    g1_store_asic_input_word(G1_REG_CORE_JOB_META_94, 0x3f26u, false);
    g1_store_asic_input_word(G1_REG_CORE_JOB_META_28, 0x3f22u, false);
    g1_store_asic_input_word(G1_REG_CORE_JOB_META_2C, 0x3f1eu, false);
    for (uint32_t i = 0; i < G1_CORE_WORK_FULL_WORDS; ++i) {
        g1_store_asic_input_word(g1_core_work_desc_addr(i), 0x3e32u + 4u * i, false);
    }
    const uint8_t high = mcu_read8(0x3e30u);
    const uint8_t low = mcu_read8(0x3e31u);
    mcu_write32(G1_REG_CORE_WORK_FRAGMENT, ((uint32_t)high << 8) | low);
}

/* 0x22200. Traversal direction is independent of the byte order on output. */
void g1_read_asic_output_words(uint32_t source, uint32_t destination, uint8_t count,
                              bool reverse_words)
{
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t index = reverse_words ? (uint32_t)count - 1u - i : i;
        const uint32_t word = mcu_read32(source + 4u * index);
        for (uint32_t byte = 0; byte < 4u; ++byte) {
            mcu_write8(destination + 4u * i + byte, (uint8_t)(word >> (24u - 8u * byte)));
        }
    }
}
