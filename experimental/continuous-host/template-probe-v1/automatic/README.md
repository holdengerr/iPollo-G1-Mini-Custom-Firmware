# Automatic template request eligibility

The direct worker now calls probe_step after worker_progress and before drain processing. It preserves the existing single attempt, timing limits and pending_end check. The first eligible clear iteration can send the request. No deadlines are changed. Add step.inc after pending_end, replace the two-line probe_due / probe_write conditional with `if (!probe_step(l,t)) return false;` and call opportunity_save immediately after probe_save.

The optional post-stop opportunity.v1 row is G1O1 followed by session, distinct assignment windows sampled, eligible loop checks, cumulative flags, first and last check times in monotonic milliseconds, last assignment sampled and probe outcome. A missing file is unknown. A present row with zero checks records no eligible sample. Loop checks cannot measure elapsed time in any state.

| Bit value | Observed at least once |
|---:|---|
| 1 | Original template reply pending |
| 2 | Assignment waiting for dispatch |
| 4 | Existing pending_end predicate true |
| 8 | Tagged telemetry outstanding |
| 16 | Rail service prepared, active or due |
| 32 | Submission awaiting reply |
| 64 | Pool input buffered or incomplete |

Flags accumulate across sampled windows. Bit 4 includes additional reasons such as a ledger write or a known enqueue with no observed frame or terminal event. It cannot identify that event alone. Correlate with the lifecycle journal. An initial pushed job may win while its template reply remains pending. That pending reply can suppress renewal for the entire window.

In the ARM socket-pair fixture the linked step deferred during an initial template wait, a tagged telemetry request, rail preparation, a pending submission and partial pool input. On the sixth check it sent once. Flags totaled 125. These states were supplied by the test with shortened validity. The fixture exercises the worker decision function independently of real event timing and does not measure the on-device frequency of clear opportunities.
