#include "link.h"
#include "history.h"
#include "receipt.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#ifdef GL_FREESTANDING_TEST
_Noreturn void gl_exit(int code);
#undef assert
#define assert(expr) do { if (!(expr)) gl_exit(__LINE__ % 250 + 1); } while (0)
#endif

/* Synthetic fixtures only. No pool or UART. */
static struct gl_mcu m;
static struct gl_host h;
static uint8_t work[GL_WORK], job[GL_JOB_SIZE], started[GL_META];
static uint8_t result[GL_RESULT_SIZE], ack[GL_META];
static unsigned launches, copies, calls, admitted, marker;
static enum gl_status sent;
static enum gl_verdict disposition;
static uint32_t cleared_sent, cleared_unsent, retired_job;

static void finish(uint8_t *p, size_t n)
{
    uint16_t crc = gl_crc(p + 2, n - 4);
    p[n-2] = crc >> 8;
    p[n-1] = crc;
}

static void trace(void *ctx, enum gl_event e, uint32_t generation, uint32_t id, uint8_t depth)
{
    (void)ctx;
    assert(generation && depth <= GL_QUEUE);
    if (e == GL_CLEAR_UNSENT) cleared_unsent = generation;
    if (e == GL_CLEAR_SENT) cleared_sent = generation;
    if (e == GL_RETIRE) retired_job = generation;
    if (e == GL_FIRST || e == GL_RETRY || e == GL_RETIRE) assert(id != 0);
}

static bool stage(void *ctx, const uint8_t *data)
{
    (void)ctx;
    assert(gl_inner(data, GL_WORK));
    ++launches;
    return true;
}

static bool copy(void *ctx, uint8_t *data)
{
    (void)ctx;
    ++copies;
    memset(data, 0, GL_RESULT);
    data[0] = 255; data[1] = 85; data[2] = 4;
    data[4] = marker;
    data[180] = copies; /* telemetry changes independently of proof identity */
    finish(data, GL_RESULT);
    return true;
}

static enum gl_status send(void *ctx, const uint8_t *data)
{
    (void)ctx;
    if (sent == GL_OK) memcpy(result, data, GL_RESULT_SIZE);
    return sent;
}

static enum gl_verdict admit(void *ctx, uint32_t session, uint32_t gen,
                             uint32_t id, const uint8_t *payload)
{
    (void)ctx;
    assert(session == h.session && gen >= h.cutoff && gen <= h.issued && id);
    assert(gl_inner(payload, GL_RESULT));
    ++calls;
    if (!payload[4]) return GL_INVALID;
    if (disposition == GL_ADMITTED) ++admitted;
    return disposition;
}

static void issue(bool clean)
{
    ++work[10];
    finish(work, GL_WORK);
    assert(gl_job(&h, work, clean, job) == GL_OK);
}

static void start(void)
{
    assert(gl_apply(&m, job, sizeof job, stage, NULL, started) == GL_OK);
    assert(gl_started(&h, started, sizeof started) == GL_OK);
    assert(h.started == h.issued && h.started == m.job);
}

static void reset(void)
{
    assert(gl_mcu_init(&m, 42, 10));
    assert(gl_host_init(&h, 42));
    m.trace = trace;
    copies = calls = admitted = launches = marker = cleared_sent = cleared_unsent = retired_job = 0;
    sent = GL_OK;
    disposition = GL_ADMITTED;
    memset(work, 0, sizeof work);
    work[0] = 255;
    work[1] = 85;
    issue(true);
    start();
}

static void capture(unsigned index)
{
    marker = index;
    assert(gl_capture(&m, true, copy, NULL) == GL_OK);
}

static void tx(uint32_t now)
{
    assert(gl_poll_tx(&m, now, send, NULL) == GL_OK);
}

static void receive(enum gl_verdict expected)
{
    assert(gl_receive(&h, result, sizeof result, admit, NULL, ack) == GL_OK);
    assert(ack[3] == expected);
}

static void retire(void)
{
    assert(gl_ack(&m, ack, sizeof ack) == GL_OK);
}

static void tagged_successor(void)
{
    reset();
    start(); /* lost start reply */
    assert(launches == 1);
    assert(gl_capture(&m, false, copy, NULL) == GL_IDLE);
    capture(1);
    tx(0);
    receive(GL_ADMITTED);
    uint8_t delayed[GL_META];
    memcpy(delayed, ack, sizeof ack);
    tx(10);
    receive(GL_ADMITTED);
    assert(calls == 1);
    capture(2);
    retire();
    assert(m.depth == 1);
    assert(gl_ack(&m, delayed, sizeof delayed) == GL_IDLE); /* before B */
    gl_write(ack, GL_ACK, GL_ADMITTED, 42, 1, 2, NULL);
    assert(gl_ack(&m, ack, sizeof ack) == GL_IDLE); /* B not sent yet */
    tx(10);
    assert(gl_ack(&m, delayed, sizeof delayed) == GL_IDLE); /* after B */
    assert(m.depth == 1);
    receive(GL_ADMITTED);
    assert(admitted == 2);
    retire();
    assert(m.depth == 0 && m.count[GL_FIRST] == 2 && m.count[GL_RETRY] == 1);
    assert(m.count[GL_IGNORED] == 3 && m.ready_polls == 3);
}

static void queue(void)
{
    reset();
    for (unsigned i = 1; i <= GL_QUEUE; ++i) capture(i);
    assert(gl_capture(&m, true, copy, NULL) == GL_IDLE);
    assert(gl_capture(&m, true, copy, NULL) == GL_IDLE);
    assert(m.count[GL_BLOCKED] == 2 && copies == GL_QUEUE && m.peak == GL_QUEUE);
    uint8_t a[GL_QUEUE][GL_META];
    for (unsigned i = 0; i < GL_QUEUE; ++i) {
        tx(0); receive(GL_ADMITTED);
        memcpy(a[i], ack, GL_META);
    }
    for (unsigned i = GL_QUEUE; i; --i)
        assert(gl_ack(&m, a[i-1], GL_META) == GL_OK);
    assert(!m.depth && m.count[GL_RETIRE] == GL_QUEUE);
    capture(9);
    tx(3);
    assert(gl_ack(&m, a[0], GL_META) == GL_IDLE); /* released slot reused */
    receive(GL_ADMITTED); retire();
    assert(admitted == GL_QUEUE + 1);
}

static void replace(void)
{
    reset();
    capture(1); tx(0);
    uint8_t first[GL_RESULT_SIZE];
    memcpy(first, result, sizeof first);
    capture(2);
    issue(false); start();
    assert(m.depth == 2 && m.job == 2 && m.cutoff == 1);
    disposition = GL_STALE; /* validation callback can revoke same-height work */
    receive(GL_STALE); retire();
    assert(retired_job == 1 && calls == 1);
    tx(1);
    capture(3);
    issue(true); /* dropped before reaching MCU */
    receive(GL_STALE); /* previously unseen result rejected at issue time */
    assert(calls == 1);
    uint8_t lost[GL_JOB_SIZE];
    memcpy(lost, job, sizeof lost);
    issue(false); start();
    assert(m.job == 4 && m.cutoff == 3 && !m.depth);
    assert(m.count[GL_CLEAR_SENT] == 1 && m.count[GL_CLEAR_UNSENT] == 1);
    assert(cleared_sent == 1 && cleared_unsent == 2);
    assert(gl_ack(&m, ack, sizeof ack) == GL_IDLE);
    assert(gl_apply(&m, lost, sizeof lost, stage, NULL, started) == GL_IDLE);
    assert(gl_poll_tx(&m, 120, send, NULL) == GL_IDLE);
    memcpy(result, first, sizeof first);
    receive(GL_STALE);
    assert(calls == 1 && launches == 3);
}

static int receipt_probe(void *ctx, uint32_t session, uint32_t id, struct gl_receipt *out)
{
    unsigned mode=*(unsigned *)ctx;
    struct gl_frame f;
    assert(gl_read(result,sizeof result,&f) && f.id==id && f.session==session);
    out->session=session;
    out->row.job=f.job;
    out->row.id=id;
    out->row.verdict=GL_ADMITTED;
    memcpy(out->row.data,f.data,GL_RESULT);
    switch (mode) {
    case 0: return GL_IDLE;
    case 1: return GL_OK;
    case 2: ++out->session; break;
    case 3: ++out->row.job; break;
    case 4: ++out->row.id; break;
    case 5: out->row.data[180]^=1; break;
    case 6: out->row.verdict=GL_BUSY; break;
    case 7: return GL_ERROR;
    case 8: return 5;
    case 9: out->row.data[4]^=1; break;
    }
    return GL_OK;
}

static void replay(void)
{
    reset();
    capture(1); tx(0);
    disposition = GL_BUSY;
    assert(gl_receive(&h, result, sizeof result, admit, NULL, ack) == GL_IDLE);
    disposition = GL_ADMITTED;
    tx(10); receive(GL_ADMITTED); retire();
    uint8_t saved[GL_RESULT_SIZE];
    memcpy(saved, result, sizeof saved);
    result[20] ^= 1;
    finish(result + 16, GL_RESULT);
    finish(result, sizeof result);
    assert(gl_receive(&h, result, sizeof result, admit, NULL, ack) == GL_ERROR);
    capture(1); tx(11); receive(GL_DUP); retire();
    capture(0); tx(12); receive(GL_INVALID); retire();
    assert(admitted == 1 && calls == 3);
    for (unsigned i = 2; i < GL_HISTORY + 2; ++i) {
        capture(i); tx(13); receive(GL_ADMITTED); retire();
    }
    memcpy(result, saved, sizeof saved);
    receive(GL_STALE);
    assert(admitted == 1 + GL_HISTORY);
    unsigned original=calls;
    for (unsigned mode=0;mode<10;++mode) {
        memset(ack,0,sizeof ack);
        int rc=gl_receive_with_history(&h,result,sizeof result,admit,NULL,ack,receipt_probe,&mode);
        assert(calls==original && admitted==1+GL_HISTORY);
        if (mode>=2) {
            assert(rc==GL_ERROR && !ack[0]);
        } else {
            struct gl_frame f;
            assert(rc==GL_OK && gl_read(ack,sizeof ack,&f) && f.kind==GL_ACK);
            assert(f.session==h.session && f.job==1 && f.id==1);
            assert(f.verdict==(mode ? GL_ADMITTED : GL_STALE));
        }
    }
}

static void limits(void)
{
    reset();
    m.ready_polls = UINT32_MAX;
    assert(gl_capture(&m, false, copy, NULL) == GL_IDLE);
    assert(m.saturated && m.ready_polls == UINT32_MAX);
    h.issued = 65534;
    issue(true); start();
    capture(9); tx(0); receive(GL_ADMITTED);
    issue(true); start();
    capture(10); tx(0);
    assert(m.job == 65536 && gl_ack(&m, ack, sizeof ack) == GL_IDLE);
    receive(GL_ADMITTED);
    gl_write(ack, GL_ACK, GL_ADMITTED, 41, 65536, 2, NULL);
    assert(gl_ack(&m, ack, sizeof ack) == GL_IDLE);
    gl_write(ack, GL_ACK, GL_ADMITTED, 42, 65535, 2, NULL);
    assert(gl_ack(&m, ack, sizeof ack) == GL_IDLE);
    receive(GL_ADMITTED); retire();
    h.issued = UINT32_MAX - 1;
    issue(true); start();
    assert(gl_job(&h, work, true, job) == GL_ERROR);
    m.last_id = UINT32_MAX - 1;
    capture(11); tx(0); receive(GL_ADMITTED); retire();
    assert(gl_capture(&m, true, copy, NULL) == GL_ERROR && m.failed && copies == 3);
    assert(gl_host_init(&h, 43));
    assert(gl_receive(&h, result, sizeof result, admit, NULL, ack) == GL_IDLE);

    reset();
    capture(4);
    sent = GL_IDLE;
    assert(gl_poll_tx(&m, 0, send, NULL) == GL_IDLE && !m.count[GL_FIRST]);
    sent = GL_OK;
    tx(UINT32_MAX - 4);
    assert(gl_poll_tx(&m, 4, send, NULL) == GL_IDLE);
    tx(5); tx(15);
    assert(gl_poll_tx(&m, 25, send, NULL) == GL_IDLE);
    assert(!m.depth && m.count[GL_EXPIRE] == 1 && m.count[GL_RETRY] == 2);
    capture(5);
    sent = GL_ERROR;
    assert(gl_poll_tx(&m, 27, send, NULL) == GL_ERROR && m.failed);
    assert(m.count[GL_FIRST] == 1);
}

static void damaged(void)
{
    reset();
    capture(7); tx(0); receive(GL_ADMITTED);
    for (size_t i = 0; i < sizeof ack; ++i) {
        ack[i] ^= 1;
        assert(gl_ack(&m, ack, sizeof ack) == GL_IDLE);
        ack[i] ^= 1;
    }
    for (size_t i = 0; i < sizeof result; ++i) {
        result[i] ^= 1;
        assert(gl_receive(&h, result, sizeof result, admit, NULL, ack) == GL_IDLE);
        result[i] ^= 1;
    }
    for (size_t n = 0; n < sizeof job; ++n)
        assert(gl_apply(&m, job, n, stage, NULL, started) == GL_IDLE);
    job[55] ^= 1;
    finish(job, sizeof job);
    assert(gl_apply(&m, job, sizeof job, stage, NULL, started) == GL_IDLE);
    finish(job + 16, GL_WORK);
    finish(job, sizeof job);
    assert(gl_apply(&m, job, sizeof job, stage, NULL, started) == GL_IDLE);
    assert(launches == 1 && m.depth == 1 && calls == 1);
}

static unsigned pending_count(void)
{
    unsigned n = 0;
    for (unsigned i=0; i<GL_QUEUE; ++i) n += !!h.pending[i].id;
    return n;
}

static void pending_identity(void)
{
    reset();
    capture(7); tx(0);
    uint8_t first[GL_RESULT_SIZE];
    memcpy(first,result,sizeof first);
    disposition = GL_BUSY;
    assert(gl_receive(&h,result,sizeof result,admit,NULL,ack)==GL_IDLE);
    assert(pending_count()==1);
    result[20] ^= 1;
    finish(result+16,GL_RESULT);
    finish(result,sizeof result);
    assert(gl_receive(&h,result,sizeof result,admit,NULL,ack)==GL_ERROR);
    disposition = GL_ADMITTED;
    /* Other three slots may progress while this one awaits admission. */
    for (unsigned i=2;i<=GL_HISTORY+1;++i) {
        capture(10+i); tx(1); receive(GL_ADMITTED); retire();
    }
    memcpy(result,first,sizeof first);
    receive(GL_ADMITTED);
    unsigned before = calls;
    receive(GL_ADMITTED); /* retry after lost ACK */
    assert(calls==before);
    retire();
    assert(!m.depth && admitted == GL_HISTORY+1);
    assert(h.seen[1].id==GL_HISTORY+1 && !pending_count());
    capture(7); tx(2); receive(GL_DUP); retire();
    assert(calls==before);
}

static void pending_exhaustion(void)
{
    reset();
    capture(1); tx(0);
    disposition = GL_BUSY;
    /* Emulate new IDs arriving after earlier deferrals expired remotely. */
    for (unsigned i=1; i<=GL_QUEUE+1; ++i) {
        result[15]=(uint8_t)i;
        finish(result,sizeof result);
        int status = gl_receive(&h,result,sizeof result,admit,NULL,ack);
        assert(status==(i<=GL_QUEUE ? GL_IDLE : GL_ERROR));
    }
    assert(pending_count()==GL_QUEUE && !admitted);
    issue(true);
    assert(!pending_count());
    result[15]=1;
    finish(result,sizeof result);
    receive(GL_STALE);
}

static uint16_t reference_crc(const uint8_t *data, size_t n)
{
    uint16_t reg = 0;
    for (size_t i = 0; i < n; ++i) {
        reg ^= (uint16_t)data[i] << 8;
        for (unsigned bit = 0; bit < 8; ++bit)
            reg = (uint16_t)((reg << 1) ^ ((reg & 0x8000) ? 0x1021 : 0));
    }
    return reg;
}

static enum gl_status parts(void *ctx, const uint8_t prefix[16],
                            const uint8_t data[GL_RESULT], const uint8_t trailer[2])
{
    struct gl_slot *slot = ctx;
    assert(data == slot->data);
    gl_write(result, GL_PROOF, 0, m.session, slot->job, slot->id, data);
    assert(!memcmp(result, prefix, 16));
    assert(!memcmp(result+GL_RESULT_SIZE-2, trailer, 2));
    assert(reference_crc(result+2, GL_RESULT_SIZE-4) ==
           ((uint16_t)trailer[0] << 8 | trailer[1]));
    return sent;
}

static void fragmented(void)
{
    uint8_t payload[GL_JOB_SIZE];
    for (unsigned i = 0; i < sizeof payload; ++i)
        payload[i] = (uint8_t)(i ^ (i << 3) ^ (i >> 5));
    for (unsigned n = 0; n <= sizeof payload; ++n)
        assert(gl_crc(payload, n) == reference_crc(payload, n));
    reset();
    capture(7);
    struct gl_slot *s = &m.queue[0];
    sent = GL_IDLE;
    assert(gl_poll_parts(&m, 1, parts, s) == GL_IDLE && !s->attempts);
    sent = GL_OK;
    assert(gl_poll_parts(&m, 2, parts, s) == GL_OK && s->attempts == 1);
    receive(GL_ADMITTED);
    assert(gl_poll_parts(&m, 11, parts, s) == GL_IDLE);
    assert(gl_poll_parts(&m, 12, parts, s) == GL_OK && s->attempts == 2);
    receive(GL_ADMITTED);
    retire();
    assert(!m.depth && admitted == 1 && calls == 1);
    capture(8);
    sent = GL_ERROR;
    assert(gl_poll_parts(&m, 13, parts, s) == GL_ERROR && m.failed);
    assert(!s->attempts && gl_poll_tx(&m, 14, send, NULL) == GL_ERROR);
}

static struct gl_history history;
static uint32_t trace_turn;
static void retain(void *ctx, enum gl_event event, uint32_t gen, uint32_t id, uint8_t depth)
{
    assert(gl_record_event(ctx, trace_turn, event, gen, id, depth));
}

static void blocked_history(void)
{
    struct gl_record row, saved;
    reset();
    for (unsigned i = 0; i < GL_QUEUE; ++i) capture(i+1);
    assert(!gl_oldest(&history) && !gl_copy_event(&history, 1, &row));
    m.trace = retain;
    m.trace_ctx = &history;
    for (trace_turn = 0; trace_turn < 64; ++trace_turn)
        assert(gl_capture(&m, true, copy, NULL) == GL_IDLE);
    assert(m.depth == GL_QUEUE && copies == GL_QUEUE && m.count[GL_BLOCKED] == 64);
    assert(history.sequence == 128 && history.rows == 2 && gl_oldest(&history) == 1);
    for (unsigned i = 0; i < 128; ++i) {
        assert(gl_copy_event(&history, i+1, &row));
        assert(row.seq == i+1 && row.span == 1 && row.turn == i/2);
        assert(row.job == 1 && !row.id && row.depth == GL_QUEUE);
        assert(row.event == ((i & 1u) ? GL_BLOCKED : GL_OBSERVED));
    }
    assert(gl_copy_event(&history, 1, &saved));
    for (unsigned i = 0; i < 31; ++i) {
        trace_turn += 2;
        assert(gl_capture(&m, true, copy, NULL) == GL_IDLE);
    }
    assert(history.rows == 33 && gl_oldest(&history) == 65);
    assert(!gl_copy_event(&history, 64, &row));
    assert(gl_copy_event(&history, 65, &row) && row.turn == 32);
    assert(saved.turn == 0 && saved.seq == 1);
    assert(gl_capture(&m, true, copy, NULL) == GL_IDLE);
    assert(history.rows == 34 && gl_oldest(&history) == 129);
    issue(true);
    start();
    for (unsigned i = 0; i < GL_QUEUE; ++i) {
        assert(gl_copy_event(&history, history.sequence-GL_QUEUE+i, &row));
        assert(row.job == 1 && row.id == i+1 && row.event == GL_CLEAR_UNSENT);
    }
    assert(gl_copy_event(&history, history.sequence, &row) && row.job == 2 && row.event == GL_LAUNCH);
    assert(!gl_record_event(&history, 0, GL_EVENTS, 2, 0, 0));
    history.sequence = UINT32_MAX;
    assert(!gl_record_event(&history, 0, GL_OBSERVED, 2, 0, 0));
    assert(history.sequence == UINT32_MAX);
}

int main(void)
{
    assert(gl_crc((const uint8_t *)"123456789", 9) == 0x31c3);
    blocked_history();
    fragmented();
    tagged_successor();
    queue();
    replace();
    replay();
    limits();
    damaged();
    pending_identity();
    pending_exhaustion();
#ifndef GL_FREESTANDING_TEST
    printf("PASS 10 groups, MCU=%zu host=%zu frame=%u/%u/%u bytes\n",
           sizeof m, sizeof h, GL_JOB_SIZE, GL_RESULT_SIZE, GL_META);
#endif
    return 0;
}
