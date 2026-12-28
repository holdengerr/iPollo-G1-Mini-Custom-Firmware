#ifndef G1_RAIL_PROBE_H
#define G1_RAIL_PROBE_H

#include "bootstrap.h"

/* Caller must have completed the source C0 bootstrap path, which leaves
 * PAGE=1.  This returns a raw controller word, never an ASIC-pin voltage. */
uint32_t g1_c0_page1_raw_word(const struct boot_io *io);

#endif
