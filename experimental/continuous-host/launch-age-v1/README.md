# Thermal freshness during launch

For the staged direct worker with host_rx observation, include age.inc before observed_delivery. Call age_note(kind) in its successful branch after the kind counter increments. Attempt (void)age_save() after pl_close during teardown. The worker holds up to 240 rows in memory and does no extra file I/O during active work. This is an optional diagnostic, with no influence on stop handling or the worker exit code.

The private launch-age.v1 header is G1LA1 followed by session, row count and invalid flag. Require the expected session, a zero invalid flag, exactly the declared number of rows and a matching trial summary before comparing runs.

Rows give job, selected thermal sequence, selected floor ms, status ms and confirmed start ms. Reject zero selection or floor, backward time, inconsistent job order or mismatched counts. A zero start indicates no accepted STARTED callback recorded for that status. Preserve these incomplete rows separately. A dispatch without a status has no row and must be reconciled against the dispatch ledger.

Status and start use the supervisor input tick. The floor in force at that tick is selected UART thermal arrival minus the 20 ms allowance. Subtract the floor from each tick to measure the elapsed time used by the freshness check. The strict limit is 1000 ms. A tied pair can reflect buffered delivery. These observations do not establish sensing time, MCU execution time, electrical protection, or wire latency. A changed selection between paired callbacks invalidates the series. The existing protections remain authoritative.

## Checking a completed trial

Call reconcile(data, session, frames, report) from age.py only after validating the base trial. Supply the exact diagnostic bytes, verified session, ordered U records and in-memory report with integer generation keys. The returned digest identifies the supplemental bytes. The original parent seal does not cover this additional file.

Match each job to the separate dispatch and status traces. The selected U record must have a preparse time exactly 20 ms after the recorded floor. The per-byte supervisor checks make the following ordering possible even at identical millisecond timestamps.

    selected check <= status <= STARTED callback <= first observed start <= next U preparse

The next U constraint applies only when a later record exists. Use the selected sequence to resolve timestamp ties. For an observed MCU launch turn the two adjacent thermal **send** turns bound the launch strictly under the single-grant implementation. The next conversion can precede launch. Missing launch turns remain unobserved. A 999 ms age leaves one millisecond to the strict threshold in the recorded clock domain. It does not guarantee another operation will fit.

An incomplete row, invalid header or inconsistent linkage disqualifies this supplemental comparison. Keep the original trial evidence and its independent score. The diagnostic cannot establish physical sample time or a successful stop.
