# Saved host-window yield decomposition

This source-only tool reads original `host.stdout` JSON lines. It never contacts
the miner, mutates an archive, or estimates electrical frequency. Run
`python analyze.py <absolute-path-to-host.stdout>`. The synthetic parser checks
run with `python test_analyze.py`.

| Saved live window | Dispatch / min | ACKed CMD04 / min | Accepted pool count / min | ACKed CMD04 per dispatch | ACK-to-next-dispatch sum |
| --- | ---: | ---: | ---: | ---: | ---: |
| Hybrid hour v8, 3600.09 s | 2.483 | 0.950 | 0.617 | 0.383 | 642.17 s, 56 gaps |
| V9 continuation, 1200.08 s | 2.450 | 0.750 | 0.650 | 0.306 | 190.54 s, 15 gaps |
| Clock reassertion, 1200.02 s | 2.450 | 1.000 | 0.650 | 0.408 | 366.32 s, 20 gaps |

These are counts from three different, unmatched windows. Accepted count is
not difficulty weighted here; the run-specific independent auditors separately
established all accepted difficulty-1 responses. The hybrid hour has 149
work dispatches and 149 CMD01 acceptances. The V9 and clock windows have 49
each. No work-acceptance deficit appears in these three windows. The hour's
ACK-to-next-dispatch sum is 17.8% of its host window. Even eliminating all of
that gap while preserving the observed active-work proof cadence would yield
about 1.16 ACKed proofs/min, below the archived stock A1 raw 2.75/min count.
That 1.16 calculation is a scheduling upper-bound illustration, **not** a
predicted ASIC result. V9 made same-work continuation possible and still
recorded fewer proofs/min in its unmatched window. The clock-screen candidate
also showed no accepted-work gain. The historical stock A1 lacked per-share
credited difficulty and was not a matched control.

The hour has 92 `changed_job` work dispatches versus 57
`initial_or_post_result`; V9 has 48 versus one. The custom host is feeding the
ASIC at a stock-like work rate. The missing yield is upstream of host pool
submission: only 57, 15, and 20 CMD04 frames reached the host in the three
windows. The records do not distinguish fewer physical ASIC solutions from
different reset cadence, run continuity, latch loss, or unmeasured clock effects.

## Next firmware hypothesis

Stock-equivalent **short-recovery** reset-spin duration is a bounded candidate
after the transport retry is qualified, but it is **not yet the strongest
next live performance test**. Exact instruction replay counted 913 versus 408
instructions at spin argument 100, and 90,013 versus 40,008 at argument
10,000 for stock versus linked custom helper. The duration difference is real
in retired instructions; elapsed pulse time and electrical effect are unknown.
The reset helper is used in both initial A4 bringup and later watchdog rescue.
Changing the shared helper would combine two variables. A one-variable test
would change only the rescue call/body while retaining the physically proven
custom A4, work input, clock/rails and watchdog sample cadence. It needs an
instruction replay confirming the same MMIO order and a witness or host
receipt showing that at least one rescue actually occurred. The saved hour
archive did not capture rescue counts. The half-watchdog attempt ended on an
unframed UART/result timeout, so it did not establish whether sample cadence
improves or worsens yield. Repeating a 20-minute spin screen without known
rescue exposure could return a no-effect result that does not test the
hypothesis.

The bounded experiment sequence is therefore: qualify the result-retry
transport on one controlled fault, observe or establish rescue exposure with
the unchanged hour-v8 candidate, then compare a rescue-only stock-spin body
under matched host policy. Keep original thermal and three-rescue limits. The
factory bootstrap remains a separate blocker: the source-built loader and
application exist, but no observed boot selection path excludes earlier stock
application execution. No host-policy source edit is justified by this timing
decomposition.

## Evidence and limits

- Hybrid hour: `outputs/custom-pipeline-overnight/hardware/runs/hour-v3-lane1-20261204-134455z/attempt-archive/stage/hour-attempt/host.stdout` and its independent `analysis/HOUR_AUDIT.json`.
- V9: `outputs/custom-pipeline-overnight/hardware/runs/continue4-v9-20261204-161409Z/attempt-archive/hour-attempt/host.stdout` and its independent live result.
- Clock: `outputs/custom-pipeline-overnight/hardware/runs/clock-reassert-operator/attempt-archive/hour-attempt/host.stdout` and `fixture-audit.json`.
- Reset instructions and missing rescue witness: `outputs/parallel-engineering/asic-engine/g22_hour_v8_yield_path_audit_v1/HANDOFF.md` and `CLOCK_PATH_AUDIT_ADDENDUM.md`.

The script refuses truncated work acceptance, including the separate
half-watchdog run. It uses same-boot monotonic timestamps, not target wall
clock. ACK-to-next-dispatch time is host scheduling time. On V9 the MCU may
continue work after ACK, so that gap is not necessarily ASIC idle time.
