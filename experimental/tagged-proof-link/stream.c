#include "link.h"

void gl_feed(struct gl_stream *s, uint8_t byte, gl_frame_fn consume, void *ctx)
{
    if (!s || s->damaged || !consume) return;
    if (s->used >= GL_JOB_SIZE) {
        s->damaged = 1;
        return;
    }
    s->bytes[s->used++] = byte;
    if (s->bytes[0] != 0xc3 || (s->used >= 2 && s->bytes[1] != 0x71)) {
        s->damaged = 1;
        return;
    }
    if (s->used < 3) return;
    size_t n = gl_size(s->bytes[2]);
    if (n && s->used < n) return;
    struct gl_frame f;
    if (!n || !gl_read(s->bytes, n, &f)) {
        /* Never reinterpret a damaged job's payload as another packet. */
        s->damaged = 1;
        return;
    }
    consume(ctx, s->bytes, n);
    s->used = 0;
}
