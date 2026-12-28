#ifndef G1_ENGINE_H
#define G1_ENGINE_H
#include "link.h"
#include "observe.h"

#ifndef GL_SESSION
#error Supply a fresh session pin for the offline experiment
#endif
_Static_assert(GL_SESSION > 0 && GL_SESSION <= UINT32_MAX, "session pin");
#ifndef GL_CORE_TARGET
#error Supply the expected bootstrap core target
#endif
_Static_assert(GL_CORE_TARGET == 1060, "v4 uses the 1060 raw-code profile");

/* Foreground turns, not physical times. Hardware calibration is outstanding. */
enum {
    RETRY_TURNS = 32768, RX_GAP_TURNS = 1024, HOST_GAP_TURNS = 2097152,
    RAIL_GAP_TURNS = 2097152, TRACE_SIZE = 32
};
enum stop_code {
    STOP_SENSOR = 1, STOP_LINK, STOP_TX, STOP_HOST, STOP_RAIL, STOP_TIMER,
    STOP_WATCHDOG, STOP_LIMIT, STOP_EXPIRED, STOP_RX, STOP_CAPTURE, STOP_ENDPOINT
};
enum extra_event {
    E_RESCUE = GL_EVENTS, E_CLEAN_FULL_DROP, E_STOP
};

struct observation {
    uint32_t sequence, turn, job, id;
    uint8_t event, depth, rescues, verdict;
};

struct engine {
    struct gl_mcu link;
    struct gl_stream rx;
    uint32_t turn, latest_host, latest_rail, latest_byte, next_job;
    uint32_t sequence, log_rows, cancelled_full, blocked_tx;
    uint8_t stop, verdict;
    struct observation log[TRACE_SIZE];
};
#endif
