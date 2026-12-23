# Observing job refresh in the experimental host

The [V7 and V8 measurements](https://github.com/holdengerr/iPollo-G1-Mini-Research/pull/32) show long intervals between host enqueue of a result acknowledgment and observation of a new pool job. To compare the direct scheduler at 12 and 24 seconds, distinguish an unchanged assignment getting a new seed from a pool notification that superseded earlier work. Keep the ordinary replacement rules, absolute assignment expiry, protection checks and [combined launch limit](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/41).

## Recording

Use one zeroed dispatch_log per fresh trial with one serialized owner. Never reuse after an error. Call dispatch_note in the existing worker evidence check before permission to issue the next job. Use the following arguments after the state pointer.

1. Consecutive issued and confirmed generation counts, both starting at zero. Cross-check against the admission and serial records. Require the same nonzero session, matching stored job numbers and a validated STARTED before advancing confirmation.
2. Assignment number from the stored issued job. A newer notification can already be pending. Do not use the scheduler's current template. Assignment numbers can skip when an unsent job is superseded.
3. The scheduler's original monotonic issue time in milliseconds and the job's 32-bit assignment expiry in milliseconds. Both remain fixed for that generation.
4. The first available monotonic observation after validation. The helper retains the earliest recorded observation of each advancement. The caller must enforce clock continuity, the trial deadline and the separate STARTED deadline. Stop on a false return.

The scheduler records issue before attempting the UART write. A later confirmed observation brackets the intervening software path. Use the difference plus one millisecond for floor rounding. Neither endpoint measures a wire edge or physical ASIC start.

## Analysis after stop

Call dispatch_print with a checked private stream, the log, expected count and configured refresh milliseconds. Require a successful write, flush, sync, close and integrity check. Never count a missing row or incomplete terminal generation as success. This header emits at most 20 job rows. It carries no pool headers or credentials.

The schedule row gives the job count and refresh interval. Each issue row gives generation, assignment, issue time, first confirmation observation and expiry. Reconcile each assignment against the credit ledger even if no proof arrived. Check that expiry minus issue modulo 2^32 is positive and within the original 30-second validity. A refresh repeats the assignment and retains its expiry. A new assignment can replace work before the refresh interval. Do not use these values to assert that the ASIC kept running after a result. That needs separate extraction and retirement evidence, including observation gaps and any intervening rescue.

Run `cc -std=c11 -Wall -Wextra -Werror check.c -o /tmp/g1-schedule && /tmp/g1-schedule` in this directory for a synthetic three-generation example. No production startup, hardware access or performance result.
