# Late-proof host, 40-second dwell

`custom_mcu_host_async_sustained_lane1_v7_lateproof_dwell40_v1.lua` is a separate source candidate. Its sole diff from `custom_mcu_host_async_sustained_lane1_v7_lateproof_v1.lua` changes the fallback `G1_MIN_NO_PROOF_DWELL_SECONDS` from 20 to 40. It retains exact-work proof verification, prior-generation eligibility under the existing latest-height and 30-second same-height grace checks, prompt CMD05, duplicate suppression, exact ARM dispatch, lane one, and 600-second/64-work limits.

It is **physically untested**. An operator wrapper would need to pin `G1_MIN_NO_PROOF_DWELL_SECONDS=40` or leave it unset, then record the effective value. An inherited explicit 20-second value would defeat the comparison. No active package is changed by this source addition.

Local QEMU ARM Lua/PTy/native-proof-gate/fake-pool replay passed four cases: a changed-job CMD00 gap of at least 40 seconds with the dwell variable unset and exact-work proof/ACK; an eligible earlier-work proof within grace; stale-height quarantine; and duplicate suppression. Fake-pool acceptance is synthetic. The saved proof fixture and physical receipts remain outside this repository.
