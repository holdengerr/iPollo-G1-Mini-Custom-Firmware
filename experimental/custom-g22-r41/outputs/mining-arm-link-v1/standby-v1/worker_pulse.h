#ifndef WORKER_PULSE_H
#define WORKER_PULSE_H
#include <stdint.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <sys/types.h>
/* Fresh zeroed shared mapping per fork. Only this worker publishes. */
#include "rail_report.h"
struct worker_pulse { _Atomic uint64_t at; struct rail_slot diagnostic; };
struct pulse_writer { struct worker_pulse *slot; pid_t worker; };
bool pulse_publish(const struct pulse_writer *);
#endif
