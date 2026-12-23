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
python3 -B check_join.py
```

The inputs are synthetic boundary cases. The test makes no performance claim.

## Optional coverage of unsolicited reports

Use `capture.h` in the same single owner with a fresh zeroed `struct temperatures`. Call `note_temperature` on every evidence check with the latest validated sequence, sample turn, transmit offer turn, final-byte preparse stamp and current check time. The parser must perform a check before processing another byte, including in a batched read. A nested check may see the completed frame before the query is committed. Match by sequence offline. The fixed buffer holds 512 rows. Overflow, sequence gaps or failed checks are terminal. Use `temperature_summary` after service and require a successful export plus an independently pinned full receipt. The summary header gives recorded, received and selected counts.

Use `join.join(frames, queries, reads, issue_ns)` only with a complete validated stream and one fresh session under uninterrupted ownership. Strip the row labels from the U and Q records. Filter RAM observations to coherent stable pairs with the expected epoch and session. Exclude busy attempts even when their retained sequence appears plausible. Use the parent's monotonic timestamp **before** issuing the third rail command. The first two requests precede arm. Only the third releases active sampling.

The firmware must publish an odd value before acquisition, then commit the next even value after validating the conversion. Pre-work and first-rail phases each commit at least one unsequenced acquisition. In active phase each sequenced acquisition commits exactly once. No reset, rollover or intervening producer is allowed. The RAM sequence then equals a fixed even offset plus twice the UART sequence. Startup phases are 1 and 2, active phase is 3. Do not include parked readings. The reducer retains an offset range when exact alignment is unavailable.

- For an upper bound on delivery through host validation, a read of a strictly earlier generation provides a lower limit on acquisition time. A fresh request also precedes its own conversion. Use the first check after validation, including millisecond rounding.
- For a lower bound, a read that has reached the frame even at the largest candidate offset finishes after its conversion. Final-byte validation occurs after the preparse stamp. Only a lower bound above 20 ms demonstrates lateness.
- Report covered, late and inconclusive counts separately. A repeated temperature value conveys no timing information. No result authorizes operation or establishes physical sampling latency, electrical shutdown or an upper bound on future behavior.

## Keeping the two temperature paths separate

The direct worker uses [freshness.h](freshness.h) to check Linux monotonic timestamps. Supply the previous and current **RAM** floors and their corresponding sensor words to `g1_ram_pair`. Reject a missing sensor flag or a hold separately. A repeated floor must have the same word. Neither a busy read nor another serial message can renew it. At a replacement both the prior and the new reading must still be usable. The parent must verify session, phase, command counts and coherent generations before exposing a reading.

For sequence one on the paired firmware, use `g1_first_bracket` with the reservation **before** the third rail command and the check **after** final-byte validation. The difference between the truncated timestamps must be below 20 ms to include the rounding allowance. Require the post-arm state, a pending request, sequence one and turn zero. Check for expiry even without a complete frame. For a tagged sample use the matching request. For other reports a short parser interval alone cannot establish conversion age.

The worker can call `note_temperature` immediately after validation and again at the next evidence check. An unchanged duplicate preserves the earlier check. Continue to enforce serial continuity, alarms, tagged request expiry and all independent stop requirements. These helpers cannot establish provider qualifications or trip an unresponsive device.
