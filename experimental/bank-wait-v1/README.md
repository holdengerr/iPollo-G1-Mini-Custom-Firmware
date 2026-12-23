# Short waits across a 32-bit counter wrap

This standalone helper compares ticks during one short bank initialization wait. A direct comparison against an absolute deadline can skip the wait. For example, a ten-tick wait beginning at 4,294,967,291 has an unsigned target of 5. The starting count already exceeds 5. Subtracting the origin modulo 2^32 gives zero initially and ten at the target.

## Use and limits

* Require a known counter identity, one boot, monotone unit increments and a window much shorter than half the counter range. Initialize a fresh uint32_t prior to zero for each new wait and retain the same origin and tick count.
* BANK_WAIT means the target has not been reached. Repeated counter values stay in this state. Independently limit polling, service other mandatory duties and honor any earlier deadline. A finite poll count cannot bound a stalled read.
* BANK_INVALID means the observed elapsed ticks moved backward or reached the half range. Abort initialization through the stop path before any further bank configuration.
* BANK_DONE means only that the tick threshold was reached. Require separate evidence of freshness, continuity and actual elapsed time. A forward jump, missed events, a reset near rollover or multiple wraps may be indistinguishable from plausible readings.

Run in this directory with assertions enabled.

    cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined check.c -o /tmp/g1-bank-wait
    /tmp/g1-bank-wait

The tests cover a ten-tick delay on both sides of rollover, repeated readings, reversal, reset and the half-range boundary. The helper was also linked into a separate experimental RV32 image. No hardware access, interrupt handler, physical timing result or deployment target is included.
