#ifndef G1_SENSE_H
#define G1_SENSE_H
#include <stdint.h>
#include <stdbool.h>

/* One writer, no interrupt path. Reserved explicitly by the paired linker.
 * The command observer is independent of the thermal generation. It counts
 * requests actually seen by this MCU, never unobserved bus writes. */
struct sense_slot {
    uint32_t session, seq, inverse, packed, phase, commands;
};
_Static_assert(sizeof(struct sense_slot)==24,"bridge layout");
extern volatile struct sense_slot g1_sense_ram;
enum { S_PRE=1, S_FIRST=2, S_ACTIVE=3, S_PARK=4 };
void sense_begin(void);
bool sense_pre(void);
bool sense_request(uint32_t word);

static inline bool sense_valid(uint16_t bcd)
{
    if (!bcd || bcd>=0x1951u) return false;
    for (unsigned i=0;i<4;i++)
        if (((bcd>>(4*i))&15)>9) return false;
    return true;
}
#endif
