# Held prior-CMD04 continuation profile

This source-only candidate extends `../hour-prior-cmd04-observe-v1`. It has **no operator package and no physical qualification**. Its precise output SHA-256 is in `PINS.json`.

The builder requires an externally supplied, pinned frozen hour-v8 host source. It first builds the observational profile, applies `continuation.patch`, normalizes Git's optional Windows CRLF conversion, and compares the result byte-for-byte to the checked-in candidate. Example:

```sh
python build_candidate.py --base /path/to/custom_mcu_host_async_compact_v3.lua
```

The candidate handles a complete old CMD04 while a newer CMD01 is pending. It validates the old proof uniquely across retained work, checks the prior-generation ACK_PENDING witness, sends one ACK, waits for fresh ARM, rechecks pool job identity, and reissues the exact pending CMD00 under its original generation. A byte-identical retry before reissue may receive one more ACK only with a fresh prior-generation ACK_PENDING witness. A different complete CMD04 in recovery is preserved and rejected **before any further ACK**. Truncated frames do not receive ACK. No old recovery proof is submitted to the pool.

Offline QEMU/PTy replay tests use external frozen test fixtures through `G1_FROZEN_REPLAY`, `G1_CANDIDATE_HOST`, and (for the saved malformed-suffix case) `G1_SAVED_UART`. `test_pair_contract.py` uses `G1_PROJECT_ROOT` and optionally `G1_MCU_RETRY_DIR` to exercise the held MCU image's exact instruction model. These paths are not part of this source archive.

`test_recovery_replay.py` covers seven cases: suffix only; suffix then intact retry; late ARM; lost first ACK and duplicate retry; duplicate after ARM; different CRC-valid full frame during recovery; and changed pool job. `test_normal_replay.py` covers ordinary late proof, stale height, and external cutoff. The paired model confirms byte-identical MCU resend, old-work rejection in ACK_PENDING, a second ACK ignored in IDLE, and next-work admission. All results are modeled.

The fixed CMD05 has no generation token. The safety argument for a second ACK relies on exactly one UART writer and ordered UART bytes: both ACKs must be sent before reissued CMD00. A fresh ARM does not itself prove the second ACK drained. Any extra writer, unexpected phase, ambiguous proof, or changed job is a stop condition. A separate one-shot physical fault-injection fixture is the proposed qualification step; it is **not** included here.
