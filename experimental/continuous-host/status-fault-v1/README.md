# Pending launch fault receipts

The direct worker attempts to create private `status-fault.v1` once after STOP handling, disconnect and ledger close, alongside the pool fault receipt on an unsuccessful run. Include status.inc before pool_fault and call (void)status_fault(stopped) immediately after (void)pool_fault(stopped) inside the same failure block. Requires the direct worker's host_rx counters, supervisor and open trial directory. No active polling, deadline change, automatic recovery or new success receipt.

| Tag | Decimal fields after tag | Interpretation |
|---|---|---|
| G1SF1 | session, stopped, pending job, elapsed ms since first status | Receiver rejected another complete CRC-valid BCD status while waiting for start. Requires one refused byte, no delivery rejection and exactly one more status than start. |
| G1SD1 | session, stopped, launch ms, stop floor ms, run end ms | Supervisor held on SV_DEADLINE with a recorded launch at least 3000 ms old at the stop floor. Compare stop floor with run end for coincident deadlines. |

The stop flag echoes the worker's own stop check. Neither record independently proves load removal, reset, or MCU identity. Missing records are inconclusive. The current supervisor returns immediately on HOLD and the worker skips a subsequent external stop step for a held supervisor. Revisit floor interpretation if either behavior changes.

Two archived one-job streams contained their first extra status 9180 and 9480 ms after the first status. These exercise the receiver path in isolation. The 3000 ms launch guard precedes those extra replies if the launch remains outstanding. Thermal freshness can intervene even earlier because pending receivers reject thermal frames and the selected channel requires freshness within one second. G1SD1 does not require receipt of any status. The guard uses the supervisor launch timestamp, not the first status time. An early duplicate can still arrive before that guard. Neither case should extend a deadline.
