# Classify pending pool replies during proof validation

This is an offline host candidate copied from the independently reviewed `outputs/parallel-engineering/host-continuous-v3` workstream. The exact ARM Lua source is 37,520 bytes, SHA-256 `d62fcaacf27b7a0387c87a094b2b3b9ba75eae6871e990868477bec6fe0f8889`. It has not run on the miner. The paired MCU source remains a separate candidate.

The v2 host quarantines an exact-work proof whenever any pool-output byte arrives during validation. V3 exempts only complete successful responses for distinct IDs already awaiting pool replies, with no method, params, substantive error or leftover partial bytes. It queues those lines unchanged for the ordinary response handler. New jobs, unknown or duplicate IDs, rejects, malformed and incomplete lines keep the quarantine. No proof, height, work-identity, duplicate, ACK or ASIC rule changes.

The 13 ARM Lua classifier checks and ordinary, pending-recovery, and provenance fake UART/pool suites pass. A dedicated fixture shows the classification difference against v2, but its second proof is a duplicate; it proves no reclaimed submission or accepted-work gain. Full reproducible build, tests, manifests and independent review are in `outputs/parallel-engineering/host-continuous-v3/`. A job can still arrive after the validation decision and before submission.
