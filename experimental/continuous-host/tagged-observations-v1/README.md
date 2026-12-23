# Timing tagged temperature replies

This experimental C header records the interval around each freshly requested conversion on one Linux monotonic clock. The Python reducer checks the individual observations after the run. The release miner does not use this component. No device connection or timing qualification is included.

## Integration

Allocate one zeroed `struct g1_tags` per trial in the serial owner. Require exclusive ownership, a fresh session, one outstanding query and a validated response with the next request ID. The producer must begin a new conversion after accepting the request and echo its ID. The recorder cannot verify that firmware behavior.

1. Record `request` before transmitting the first byte.
2. Retain `preparse` from the check immediately before validating the final response byte.
3. After the matching parser callback, take `checked` and call `g1_tag_append` once with the request ID and sample. Treat failure as terminal. Keep the existing independent watchdog, temperature checks and stop procedures.
4. After stopping service, use `g1_tag_export` on a private stream. Require successful write, flush, sync and close. Bind the records to the session, total replies, peak age, surrounding timestamps and trial evidence before calling `audit.bounds`.

Each Q row contains the request ID, temperature sequence, MCU turn, request, preparse and checked stamps. Require the upstream receiver to check sample turns against previous transmission turns before append. The reducer additionally checks increasing sample turns. Turns are diagnostic. All timestamps use integer milliseconds rounded down. A 19 ms stamp difference has a conservative upper bound of 20 ms. A 20 ms difference fails. Unequal sample and request sequences are normal because unsolicited samples also increment the temperature sequence.

The reducer bounds the time between two MCU request observations using the earlier request stamp and the later check. Its first interval starts before the work loop and may include time waiting for pool work. Its final interval ends with the host stop acknowledgement. Neither interval measures ASIC activity. An upper bound above a deadline is inconclusive about actual elapsed time. A missing or late response cannot qualify a trial. This method gives no timing guarantee for unsolicited frames, a stalled reader or physical shutdown.

## Local check

Run in this directory with a C11 compiler and Python 3.

```sh
cc -std=c11 -Wall -Wextra -Werror check.c -o /tmp/g1-tags-check
/tmp/g1-tags-check | python3 -B check.py
```

The inputs are synthetic boundary cases. The test makes no performance claim.
