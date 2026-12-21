#include <assert.h>
#include "flight.h"

int main(void)
{
    struct flight f = {0};
    assert(!flight_get(&f, 1));
    assert(flight_read_closed(&f, 1).status == FL_WAIT);
    assert(flight_read_closed(&f, 0).status == FL_INVALID);
    unsigned completed = 0;
    unsigned cursor = 1, received = 0;
    for (unsigned g = 1; g <= 260; ++g) {
        flight_begin(&f, g);
        flight_note(&f, g, FL_RUN);
        unsigned flags = FL_RUN;
        if (g < 260 && (g + 1) % 3) {
            unsigned site = (g + 1) % 3 == 1 ? FL_PREFIX : FL_RECHECK;
            flight_note(&f, g, site);
            flight_note(&f, g, FL_COPIED);
            flight_note(&f, g, FL_FIFO);
            flight_note(&f, g, FL_DONE);
            flags |= site | FL_COPIED | FL_FIFO | FL_DONE;
            ++completed;
        }
        assert(flight_get(&f, g) == ((g << 16) | flags));
        if (g % (FL_DEPTH - 1) == 0 || g == 260) {
            while (cursor < g) {
                struct flight_read r = flight_read_closed(&f, cursor);
                assert(r.status == FL_ROW && r.next == cursor + 1);
                received += !!(r.word & FL_DONE);
                cursor = r.next;
            }
            assert(flight_read_closed(&f, cursor).status == FL_WAIT);
        }
        if (g > FL_DEPTH) assert(!flight_get(&f, g - FL_DEPTH));
    }
    assert(completed == 173);
    assert(received == completed && cursor == 260);
    struct flight_read lost = flight_read_closed(&f, 1);
    assert(lost.status == FL_MISSING && lost.next == 197);
    for (unsigned g = 1; g <= 260; ++g)
        assert(!!flight_get(&f, g) == (g > 196));
    flight_begin(&f, 262);
    assert(flight_get(&f, 262) & FL_GAP);
    assert(!flight_get(&f, 261));
    assert(flight_read_closed(&f, 261).status == FL_MISSING);
    flight_begin(&f, 263);
    struct flight_read flagged = flight_read_closed(&f, 262);
    assert(flagged.status == FL_MISSING && flagged.next == 263);
    assert(flagged.word == ((262u << 16) | FL_GAP));
    flight_begin(&f, 261);
    assert(!flight_get(&f, 262) && f.latest == UINT32_MAX);
    assert(flight_read_closed(&f, 260).status == FL_INVALID);
    flight_begin(&f, 263);
    assert(!flight_get(&f, 263));

    struct flight edges = {0};
    flight_begin(&edges, 1);
    flight_note(&edges, 1, FL_RUN);
    for (int i = 0; i < 3; ++i) flight_note(&edges, 1, FL_RESCUE);
    assert(flight_get(&edges, 1) == ((1u << 16) | FL_RUN | FL_RESCUES));
    flight_note(&edges, 1, FL_RESCUE);
    assert(flight_get(&edges, 1) & FL_GAP);
    unsigned invalid[] = {FL_FIFO, FL_FAILED_TX, FL_COPIED, FL_DONE, FL_POLL};
    for (unsigned i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
        flight_begin(&edges, i + 2);
        flight_note(&edges, i + 2, invalid[i]);
        assert(flight_get(&edges, i + 2) & FL_GAP);
    }
    flight_begin(&edges, 7);
    flight_note(&edges, 7, FL_RUN);
    flight_note(&edges, 7, FL_POLL);
    flight_note(&edges, 7, FL_RECHECK);
    assert(flight_get(&edges, 7) & FL_GAP);
    flight_begin(&edges, 8);
    flight_note(&edges, 7, FL_DONE);
    assert(!flight_get(&edges, 8));
    struct flight limit = {0};
    flight_begin(&limit, UINT16_MAX);
    assert(flight_get(&limit, UINT16_MAX) & FL_GAP);
    flight_begin(&limit, UINT16_MAX + 1u);
    assert(!flight_get(&limit, UINT16_MAX));
    return 0;
}
