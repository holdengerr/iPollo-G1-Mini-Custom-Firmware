#ifndef G1_STARTUP_THERMAL_H
#define G1_STARTUP_THERMAL_H
#include <stdbool.h>
#include <stdint.h>

/* No RAM refresh between sending A4 and selecting the UART sensor.
 * ARM is at least 400 ms after tach publication. UART arrival minus
 * the delivery bound must be strictly later than ARM. The old floor
 * still has to pass bridge_guard on the turn that selects its successor.
 * Necessary only. Keep all runtime checks and the original expiry. */
static inline bool startup_thermal_reachable(uint64_t publication,
                                             uint64_t floor_ms,
                                             uint32_t delivery_ms) {
    const uint64_t earliest_delta=401ULL+delivery_ms;
    if (!publication || !floor_ms || publication>UINT64_MAX-earliest_delta)
        return false;
    const uint64_t earliest=publication+earliest_delta;
    return floor_ms<=earliest && earliest-floor_ms<1000;
}
#endif
