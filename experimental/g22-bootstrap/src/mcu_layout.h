#ifndef G1MINI_RECONSTRUCTION_MCU_LAYOUT_H
#define G1MINI_RECONSTRUCTION_MCU_LAYOUT_H

#include "mcu_io.h"
#include "direct_regs.h"

/* Wire and RAM views for analysis. Use the width-specific accessors when
 * modeling actual MCU loads and stores, including on halfword ring cells. */
enum {
    G1_FRAME_LENGTH_TABLE_RAM = 0x3114,
    G1_RING_COUNT_RAM = 0x3e02,
    G1_RING_PRODUCER_RAM = 0x3e04,
    G1_RING_CONSUMER_RAM = 0x3e06,
    G1_REPLY_TIMER_RAM = 0x3e08,
    G1_WORK_FRAME_RAM = 0x3e2c,
    G1_RESULT_RING_RAM = 0x3f50,
    G1_RESULT_SLOT_COUNT = 64,
    G1_WORK_FRAME_BYTES = 260,
    G1_RESULT_FRAME_BYTES = 186,
    G1_UART_FIXED = 0x4f000180,
    G1_UART_HOST = 0x4f000480,
    G1_UART_RELAY = 0x4f000580,
    G1_UART_STATUS_OFFSET = 0x14,
    G1_UART_TX_READY_MASK = 0x40,
};

typedef struct {
    uint8_t sync[2];
    uint8_t command;
    uint8_t chip;
    uint8_t staged_payload[254];
    uint8_t crc_be[2];
} g1_work_wire_layout;

typedef struct {
    uint8_t sync[2];
    uint8_t command;
    uint8_t chip;
    uint8_t result_word_8c_be[4];
    uint8_t result_word_88_be[4];
    uint8_t proof_be[G1_CORE_PROOF_WORDS][4];
    uint8_t latched_status_bytes[2];
    uint8_t progress_field_be[2];
    uint8_t crc_be[2];
} g1_proof_wire_layout;

typedef struct {
    uint16_t count;
    uint16_t producer;
    uint16_t consumer;
} g1_ring_positions_layout;

_Static_assert(sizeof(g1_work_wire_layout) == G1_WORK_FRAME_BYTES, "cmd00 frame width");
_Static_assert(sizeof(g1_proof_wire_layout) == G1_RESULT_FRAME_BYTES, "cmd04 slot width");
_Static_assert(offsetof(g1_proof_wire_layout, proof_be) == 12, "42-word proof offset");
_Static_assert(offsetof(g1_proof_wire_layout, crc_be) == 184, "cmd04 CRC offset");
_Static_assert(G1_RESULT_RING_RAM + G1_RESULT_SLOT_COUNT * sizeof(g1_proof_wire_layout) == 0x6dd0,
               "Ring end touches the following timer state");

#endif
