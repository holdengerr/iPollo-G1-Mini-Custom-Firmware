# Earlier work through staged admission

Apply origin.py after the v2 ledger, paired successor fix and pending refresh overlays on disposable source. This candidate requires a unique verified earlier origin within complete history, at most 20 issued jobs, confirmed start, same session, pool, height and epoch, live deadline and no clean cutoff. It refuses multiple earlier matches including across refreshes. Current work retains its existing same-assignment rules.

The controller test used the two historical generation 63 nonce and proof payloads with generation 63 and 64 work frames. The hybrid trailer failed the direct receiver. Temporary test input used the synthetic direct status trailer and updated framing checksum. All 176 nonce and proof bytes per result stayed identical. Both observations were deliberately tagged as local job 2, with local origin 1. Historically only the second arrived under generation 64. Host timing, status and pool metadata were synthetic.

On native Linux with sanitizers and emulated ARM the controller persisted the first result, parked it and persisted the second before release. Both ACKs used job 2. Both live-eligibility submissions selected origin 1 and the original fixture pool job ID. Origin expiry or a clean update before final release revoked both rows. Expiry or a clean update after release suppressed both at the send check. A local callback captured the serialized requests.

Both writes completed before the eligibility changes. Expiry during a blocked successor write remains untested here. No physical timing, MCU operation, pool acceptance or full worker and parent receipt was established. Extra verifier work on mismatches has no measured target duration.
