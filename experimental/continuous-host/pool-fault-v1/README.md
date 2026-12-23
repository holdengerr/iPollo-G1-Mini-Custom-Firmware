# Failed trial pool diagnostics

This fragment requires the staged direct host worker with its credit log and open trial directory. Include it before the final summary routine. Call pool_fault(stopped) only if the normal end, stop, disconnect, export, record, extra receipt or ledger close checks failed. The full worker is a separate dependency.

On a failure known by ledger close, the worker attempts to create a separate private mode-0600 `pool-fault.v1` once, after STOP handling, disconnect, confirmation attempt and the original receipts. No stop, drain, timeout, retry, export, success format or exit condition changes. The line contains only numeric aggregates after the version tag.

    G1PF1 session stop_confirmed reactor_fault reconciled attempts accepted accepted_difficulty stale other_reject open short pool_unknown

* `attempts` counts recorded submit writes. It equals accepted + stale + other_reject + open + short. Open means a complete write without a matched reply. Short includes failed writes. Reservations abandoned before a send contribute nothing.
* `pool_unknown` overlaps open and short. Reconciliation requires equality to their sum, agreement between the log and pool on successful replies, difficulty and combined rejects, matching full-write count, closed pool and no log failure. The reactor code may be zero for failures elsewhere.
* A failed reconciliation makes the totals incomplete or inconsistent. Even when reconciled, these are observed host decisions only. No assignment, proof, request or raw reply is exported. A final reply with a simultaneous socket hangup or after the deadline may never be parsed. No credit is inferred or resubmitted.
* This diagnostic never qualifies a trial or fills a missing credit ledger. Preserve failed exposure and flag unavailable credit in comparisons. Missing confirmation cannot establish shutdown. Missing output is possible before log attachment, after abrupt termination, on file errors or a final directory-close failure. Do not interpret absence as zero. No new archive or scorer dependency.
