# Pending launch confirmation at fault teardown

Include prefix.inc before status_fault in the direct worker with host_rx accounting. Call (void)start_prefix(stopped) after the existing status_fault call inside the failure branch following ledger close. This routine runs after stop handling. It does not consume UART bytes, change timeouts, modify receiver state or confirm any work.

The private exclusive file start-prefix.v1 contains G1SP1 followed by eight decimal fields and a newline. Fields are session, worker stop flag, pending job, cutoff, last started job, retained length, classification and receiver failure flag. Use read.py with the independently established session. An absent, malformed or truncated file is inconclusive.

| Class | Retained bytes | Interpretation |
|---|---|---|
| 0 | 0 | Empty receiver buffer. An invalid first byte can also leave the buffer empty. |
| 1 | 1–2 | Common protocol header only. |
| 2 | 3–17 | All retained bytes match the expected STARTED message through that point. |
| 3 | 1–204 | Other contents, including a rejected complete frame. |

A prefix only identifies the message type at three bytes. The full session, job and cutoff fields require eight, twelve and sixteen bytes respectively. Even seventeen bytes cannot validate the CRC. The job and cutoff in the receipt come from the pending local launch. They do not establish which fields the sender transmitted. The sensor status must already have been accepted. An incomplete status does not qualify.

A valid complete STARTED frame follows the ordinary receiver path. The additional diagnostic provides no authority to credit a proof, retry the job or infer physical stop. See the [late ACK cases](../g22-before-status-v1/README.md).
