# Thermal freshness during launch

For the staged direct worker with host_rx observation, include age.inc before observed_delivery. Call age_note(kind) in its successful branch after the kind counter increments. Attempt (void)age_save() after pl_close during teardown. The worker holds up to 240 rows in memory and does no extra file I/O during active work. This is an optional diagnostic, with no influence on stop handling or the worker exit code.

The private launch-age.v1 header is G1LA1 followed by session, row count and invalid flag. Require the expected session, a zero invalid flag, exactly the declared number of rows and a matching trial summary before comparing runs.

Rows give job, selected thermal sequence, selected floor ms, status ms and confirmed start ms. Reject zero selection or floor, backward time, inconsistent job order or mismatched counts. A zero start indicates no accepted STARTED callback recorded for that status. Preserve these incomplete rows separately. A dispatch without a status has no row and must be reconciled against the dispatch ledger.

Status and start use the supervisor input tick. The floor in force at that tick is selected UART thermal arrival minus the 20 ms allowance. Subtract the floor from each tick to measure the elapsed time used by the freshness check. The strict limit is 1000 ms. A tied pair can reflect buffered delivery. These observations do not establish sensing time, MCU execution time, electrical protection, or wire latency. A changed selection between paired callbacks invalidates the series. The existing protections remain authoritative.
