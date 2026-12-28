/* Isolated application link only. No physical timebase has been verified.
 * The compiled path always reports unavailable. Only the instruction model
 * supplies scripted readings for successful-clock scenarios. */
#include "cadence.h"
bool tc_read(struct tc_reading *reading)
{
    (void)reading;
    return false;
}
