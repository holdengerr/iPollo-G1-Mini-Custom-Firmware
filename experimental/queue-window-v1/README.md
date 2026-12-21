# Queue accounting across missing trace packets

This offline Python 3.10+ module compares two complete counter snapshots from the experimental four-slot foreground. It has no device interface. It cannot read stock MCU traffic or beta.1 support packages. Run `python -B test_window.py` in this directory. The tests require only the standard library.

## Inputs

Pass two `Snapshot(session, turn, through, words)` objects to `compare`. The caller must have verified the same continuous foreground instance, all three ordered pages of each freeze, the enclosing packet checks and absence of saturation. Use decoded unsigned values. Retain source gaps, receiver gaps, partial packets and missing endpoints independently. The session number alone cannot prove continuity. Discard any interval spanning restart, counter ambiguity, an incomplete freeze or a stop. A failure raises `ValueError` for inconsistent counter values. The checks are necessary conditions, insufficient to authenticate a recording.

Each freeze occurs after foreground service on a multiple of 16,384 turns. The next two pages repeat its frozen turn and last event sequence. The 24 counters in page order are

| Page | Eight words |
| --- | --- |
| 0 | launches, positive READY observations, blocked observations, normal extractions, enqueues, first complete handoffs, retries, expiries |
| 1 | unsent clears, sent clears, ACK retirements, ignored ACKs, READY polls, full-queue cancellation copies, current depth, peak depth |
| 2 | admitted, stale, invalid and duplicate retirements, lost source events, lost source snapshots, deferred grants, current job |

A poll can revisit the same latch. A blocked observation can also cause a separate copy discarded during clean replacement. A delayed status can put the copy and the launch on different sides of a freeze. First and retry count the final byte handed to the UART. Physical transmission, receipt and pool acceptance each require separate evidence.

## Interpretation

- Unsents at an endpoint equal cumulative enqueues less first handoffs and unsent clears. A partial first send remains unsent by this definition. ACK retirement requires a previously completed send. Normal snapshots cease on an expiry or terminal stop.
- Capture consumes one poll per active turn and at most one additional old-latch check. Each positive observation either blocks or extracts. Each normal extraction enqueues. Successful watchdog rescues account for the residual event sequence after the twelve event counters and discarded full copies.
- The foreground always chooses the lowest eligible result ID. Each unsent slot is due. Clean replacement removes a prefix of capture generations. Remaining unsent slots are therefore a suffix of enqueues. The number from this interval is exactly the smaller of final unsent depth and new enqueues. Revisit this argument if service order or replacement policy changes.
- Each returned `new_*` range bounds a single count among results enqueued inside the interval. Ranges can be loose and their extremes need not be jointly attainable. Results already in the opening queue can retire during this interval. When the job is unchanged, `capture_job` identifies the capture generation of new enqueues only. No inference about ASIC origin or per-job attribution across a launch follows.
- Deltas can remain available when event-level attribution is censored. Missing event identities stay missing. Lost-source counters exclude host transport loss. A zero delta cannot certify coverage. Keep the tail after the last complete freeze unresolved.

There are no proof payloads, pool receipts, clock calibration or efficiency measurements in this analysis.
