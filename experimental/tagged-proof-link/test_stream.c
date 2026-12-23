#include "link.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct gl_stream stream;
static uint8_t packet[GL_JOB_SIZE], ack[GL_META];
static unsigned seen, last;

static void count(void *ctx, const uint8_t *p, size_t n)
{
    (void)ctx;
    struct gl_frame f;
    assert(gl_read(p, n, &f));
    assert(f.session == 1 && f.job == 3 && f.id == 2);
    ++seen;
    last = f.kind;
}

static void feed(const uint8_t *p, unsigned n)
{
    for (unsigned i = 0; i < n; ++i) gl_feed(&stream, p[i], count, NULL);
}

int main(void)
{
    uint8_t body[GL_WORK] = {0};
    gl_write(ack, GL_ACK, GL_ADMITTED, 1, 3, 2, NULL);
    /* A valid nested token in the payload never triggers a second callback
     * if the enclosing frame is intact. */
    memcpy(body + 127, ack, GL_META);
    gl_write(packet, GL_JOB, 0, 1, 3, 2, body);
    for (unsigned i = 0; i < GL_JOB_SIZE; ++i) {
        seen = 0;
        feed(packet, i);
        assert(!seen && stream.used == i);
        feed(packet + i, GL_JOB_SIZE - i);
        assert(seen == 1 && last == GL_JOB && !stream.used);
    }
    assert(!stream.damaged);
    seen=0;
    packet[GL_JOB_SIZE-1]^=1;
    feed(packet,sizeof packet);
    feed(ack,sizeof ack);
    assert(!seen && stream.damaged);
    memset(&stream,0,sizeof stream);
    uint8_t noise[] = {3, 0xc3, 0xc3, 0x71, 0, 4, 0xc3};
    feed(noise, sizeof noise);
    feed(ack, sizeof ack);
    assert(!seen && stream.damaged);
    /* Corrupt one byte of an otherwise zero-payload job. */
    memset(body, 0, sizeof body);
    gl_write(packet, GL_JOB, 0, 1, 3, 2, body);
    for (unsigned i = 0; i < GL_JOB_SIZE; ++i) {
        seen = 0;
        packet[i] ^= 1;
        memset(&stream,0,sizeof stream);
        feed(packet, sizeof packet);
        packet[i] ^= 1;
        feed(ack, sizeof ack);
        assert(!seen && stream.damaged);
    }
    /* Loss poisons the session even if a subsequent frame is intact. */
    for (unsigned i = 0; i < GL_JOB_SIZE; ++i) {
        seen = 0;
        memset(&stream,0,sizeof stream);
        feed(packet, i);
        feed(packet + i + 1, GL_JOB_SIZE-i-1);
        feed(ack, sizeof ack);
        assert(!seen && stream.damaged);
    }
    uint8_t proof[GL_RESULT_SIZE];
    gl_write(proof, GL_PROOF, 0, 1, 3, 2, body);
    seen = 0;
    memset(&stream,0,sizeof stream);
    feed(proof, sizeof proof);
    feed(packet, sizeof packet);
    feed(ack, sizeof ack);
    assert(seen == 3 && last == GL_ACK && !stream.used);
    printf("PASS stream: %u split points, %u corruptions, %u deletions, bounded state %zu bytes\n",
           GL_JOB_SIZE, GL_JOB_SIZE, GL_JOB_SIZE, sizeof stream);
    return 0;
}
