#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Import the pinned PR21 hosted MMIO model and static receive parser. */
#define main pinned_generation_replay_main
#include "generation_replay.c"
#undef main

static void reset_model(void)
{
    memset(&state, 0, sizeof(state));
    write_count = ready_reads = progress_reads = proof_reads = gated = resets = 0;
    ready_value = 0;
    ready_sequence_count = ready_sequence_index = 0;
    timer_pending = 0;
    struct async_ops ops = {&state, stage_run, accept_reply, ready_once,
                            ready_snapshot, collect, send_result, thermal_ok, event};
    async_init(&state.core, &ops);
}

static void make_work(uint8_t out[ASYNC_WORK_BYTES], uint8_t id)
{
    memset(out, 0, ASYNC_WORK_BYTES);
    out[0] = 0xff; out[1] = 0x55; out[2] = 0; out[3] = 0;
    out[10] = id;
    uint16_t crc = crc16(out + 2, ASYNC_WORK_BYTES - 4);
    out[258] = (uint8_t)(crc >> 8);
    out[259] = (uint8_t)crc;
}

static void feed(const uint8_t *frame, unsigned length)
{
    for (unsigned i = 0; i < length; ++i) consume_byte(&state, frame[i]);
}

static unsigned long long write_fingerprint(void)
{
    unsigned long long value = 1469598103934665603ull;
    for (unsigned i = 0; i < write_count; ++i) {
        uint32_t words[2] = {writes[i].address, writes[i].value};
        for (unsigned word = 0; word < 2; ++word)
            for (unsigned byte = 0; byte < 4; ++byte) {
                value ^= (words[word] >> (8u * byte)) & 0xffu;
                value *= 1099511628211ull;
            }
    }
    return value;
}

int main(void)
{
    uint8_t old_work[ASYNC_WORK_BYTES], new_work[ASYNC_WORK_BYTES];
    make_work(old_work, 0x11);
    make_work(new_work, 0x22);

    reset_model();
    feed(old_work, sizeof(old_work));
    if (state.core.generation != 1 || state.core.phase != ASYNC_RUNNING) return 1;
    printf("normal generation=%u phase=%u writes=%u trace=%016llx\n",
           state.core.generation, state.core.phase, write_count,
           write_fingerprint());

    reset_model();
    uint8_t stray = 0xff;
    feed(&stray, 1);
    feed(old_work, sizeof(old_work));
    printf("overlap generation=%u phase=%u\n", state.core.generation, state.core.phase);

    reset_model();
    feed(old_work, sizeof(old_work) - 1);
    feed(new_work, sizeof(new_work));
    printf("truncated_259 generation=%u new=%u\n", state.core.generation,
           state.core.generation && memcmp(state.core.current, new_work, sizeof(new_work)) == 0);

    reset_model();
    feed(old_work, sizeof(old_work) - 2);
    feed(new_work, sizeof(new_work));
    printf("truncated_258 generation=%u new=%u\n", state.core.generation,
           state.core.generation && memcmp(state.core.current, new_work, sizeof(new_work)) == 0);

    reset_model();
    feed(old_work, sizeof(old_work) - 3);
    feed(new_work, sizeof(new_work));
    printf("truncated_257 generation=%u new=%u\n", state.core.generation,
           state.core.generation && memcmp(state.core.current, new_work, sizeof(new_work)) == 0);

    uint8_t embedded[ASYNC_WORK_BYTES];
    make_work(embedded, 0x33);
    embedded[50] = 0xff; embedded[51] = 0x55; embedded[52] = 0;
    uint16_t crc = crc16(embedded + 2, ASYNC_WORK_BYTES - 4);
    embedded[258] = (uint8_t)(crc >> 8); embedded[259] = (uint8_t)crc;
    reset_model();
    feed(embedded, sizeof(embedded) - 1);
    feed(new_work, sizeof(new_work));
    printf("embedded_prefix generation=%u new=%u\n", state.core.generation,
           state.core.generation && memcmp(state.core.current, new_work, sizeof(new_work)) == 0);

    reset_model();
    feed(old_work, sizeof(old_work));
    ready_value = 1;
    if (!async_poll_once(&state.core) || state.core.phase != ASYNC_ACK_PENDING) return 2;
    feed(&stray, 1);
    const uint8_t ack[ASYNC_ACK_BYTES] = {0xff, 0x55, 5, 0, 0xa5, 0xa5, 0xbb, 0x81};
    feed(ack, sizeof(ack));
    printf("ack_overlap phase=%u generation=%u\n", state.core.phase,
           state.core.generation);

    reset_model();
    feed(old_work, sizeof(old_work));
    ready_value = 1;
    if (!async_poll_once(&state.core) || state.core.phase != ASYNC_ACK_PENDING) return 3;
    uint8_t damaged[ASYNC_WORK_BYTES];
    make_work(damaged, 0x44);
    damaged[100] = 0xff; damaged[101] = 0x55; damaged[102] = 0;
    damaged[259] ^= 0x5a;
    feed(damaged, sizeof(damaged));
    feed(ack, sizeof(ack));
    printf("ack_after_bad_work phase=%u generation=%u\n", state.core.phase,
           state.core.generation);

    reset_model();
    feed(old_work, sizeof(old_work));
    uint8_t failed_work[ASYNC_WORK_BYTES];
    make_work(failed_work, 0x66);
    failed_work[250] = 0xff; failed_work[251] = 0x55; failed_work[252] = 0;
    failed_work[259] ^= 0x5a;
    feed(failed_work, sizeof(failed_work));
    printf("phase_boundary_before phase=%u buffered=%u expected=%u\n",
           state.core.phase, state.input_count, state.expected_length);
    ready_value = 1;
    if (!async_poll_once(&state.core) || state.core.phase != ASYNC_ACK_PENDING) return 4;
    feed(ack, sizeof(ack));
    printf("phase_boundary_after phase=%u buffered=%u expected=%u\n",
           state.core.phase, state.input_count, state.expected_length);

    reset_model();
    feed(old_work, sizeof(old_work));
    const uint8_t partial_header[2] = {0xff, 0x55};
    feed(partial_header, sizeof(partial_header));
    ready_value = 1;
    if (!async_poll_once(&state.core) || state.core.phase != ASYNC_ACK_PENDING) return 5;
    feed(ack, sizeof(ack));
    printf("partial_header_transition phase=%u generation=%u\n",
           state.core.phase, state.core.generation);

    reset_model();
    make_work(failed_work, 0x77);
    failed_work[50] = 0xff; failed_work[51] = 0x55; failed_work[52] = 0;
    failed_work[100] = 0xff; failed_work[101] = 0x55; failed_work[102] = 0;
    feed(failed_work, 200);
    feed(new_work, sizeof(new_work));
    printf("two_embedded_headers generation=%u new=%u\n", state.core.generation,
           state.core.generation && memcmp(state.core.current, new_work, sizeof(new_work)) == 0);

    reset_model();
    make_work(failed_work, 0x88);
    failed_work[80] = 0xff; failed_work[81] = 0x55; failed_work[82] = 0;
    crc = crc16(failed_work + 2, ASYNC_WORK_BYTES - 4);
    failed_work[258] = (uint8_t)(crc >> 8);
    failed_work[259] = (uint8_t)crc;
    feed(failed_work, sizeof(failed_work));
    printf("valid_embedded_header generation=%u exact=%u\n", state.core.generation,
           state.core.generation &&
           memcmp(state.core.current, failed_work, sizeof(failed_work)) == 0);
    return 0;
}
