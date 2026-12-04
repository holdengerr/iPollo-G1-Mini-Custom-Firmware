# Same-job seed renewal after proof — offline host candidate

This directory is a **source-only, separately versioned** host experiment. The frozen hour V3 host, MCU image, operator package and physical receipts are unchanged. No miner access is included. The measured motivation is the hour V3 host's 621.12 s spent ARM-ready waiting for fresh pool jobs after earlier results; the pinned launcher set `G1_REQUIRE_DISTINCT_PREPOW=1`.

## What the wire and pool records establish

- The 260-byte CMD00 includes 238 pool `pre_pow` bytes, an eight-byte host seed (bytes 242–249, zero based), fixed trailer `0000000000000001`, and CRC16. This candidate keeps the exact lane-one transform and rejects a repeated eight-byte seed. A new seed makes a distinct CMD00 frame and changes the MCU's seed metadata loaded toward the ASIC. The stock G-2.54 receive path accepts a CRC-valid changed seed even with unchanged prepow. **The resulting ASIC search behavior and yield are not guaranteed.**
- CMD04 contains a *returned* eight-byte nonce and 42 proof edges, with no sent-seed or software-generation echo. The native gate constructs the proof header from pool prepow plus returned nonce; it checks the work lane against the returned nonce lane. Seed equality is not a validity condition. The pool submit JSON contains `height`, `job_id`, `edge_bits`, returned `nonce` and `pow`; it contains no host CMD00 seed.
- Two distinct proofs from the archived hour run matched the exact same gen-4 work and prepow, while the saved pool accepted two other distinct proofs under one exact job/work identity (gen 63). That demonstrates multiple valid results can exist for a job, **not** that renewing a seed will produce more or that the real pool will accept any particular renewed-seed result.
- A result may be valid against several retained same-prepow/lane CMD00 frames. This makes the physical source generation unobservable. Validity for a single exact pool job is enough for a candidate submission only if every mathematical match has the same `pool_generation` and `job_key` (job ID, height, difficulty, prepow). A match spanning different job identities is quarantined. Pool freshness, same-height grace, reconnect handling, prompt exact ACK and duplicate suppression remain unchanged.

## Narrow source change

After an exact CMD05 and independently read next ARM, dispatch a fresh unique seed for the **same latest job identity** even if its prepow equals the previous work's prepow. A different job with identical prepow remains gated by the original distinct-prepow rule. No-proof replacement behavior and its 20-second dwell remain unchanged. The `proof_candidates` event retains every mathematically matching generation. The chosen `generation_id` in `pool_submit`/`pool_response` is a **canonical exact-work reference**, not a claim of physical origin; `equivalent_generations` and `attribution_class` make that explicit.

For proof validation, frames sharing prepow and lane are one mathematical class under the native gate. The candidate invokes that gate once per class in the existing recent/eligible window, then scans **all** tracked frames for aliases of every positively validated class. The all-tracked pass matters: a matching old frame from a different pool job outside the last-16 window must still block a submission. The scan retains every frame's exact pool identity without repeating the expensive native verifier for same-class seeds. It does not make an unvalidated old-only proof eligible: if no considered class validates, the result remains unmatched. The duplicate fingerprint remains the returned nonce plus proof payload; replaying it after another seed is quarantined.

## Focused offline replay

Run from WSL Ubuntu, with the retained QEMU ARM runtime and immutable hour archive present. Set `G1_RESEARCH_WORKSPACE` if the local project is not at `/mnt/c/G1MiniReverse`:

```sh
python3 /mnt/c/G1MiniReverse/g1m-custom-firmware/experimental/continuous-host/hour-samejob-seed-v1/replay_samejob_seed.py
python3 /mnt/c/G1MiniReverse/g1m-custom-firmware/experimental/continuous-host/hour-samejob-seed-v1/replay_old_alias_window.py
```

The replay uses a PTY MCU, fake pool and actual ARM Lua/native proof gate. It takes exact archived gen-4 prepow and two independently valid proof frames; it does not copy those frames into this package. One case uses the pinned distinct-prepow setting, sends three unique same-job seeds after result/ARM, obtains two mathematically valid fake-pool acceptances, then quarantines a repeated proof. The second case deliberately disables the old distinct-prepow gate to exercise a different-job/same-prepow ambiguity: the cross-job mathematical match is quarantined after an exact ACK. The fake pool independently checks every submitted 42-cycle proof. Both cases verify that mathematically equivalent same-prepow frames cause only **one** native proof validation per lane, while all work aliases remain recorded. These tests establish host behavior, not physical ASIC yield or real-pool acceptance for a renewed seed.

The separate `replay_old_alias_window.py` fixture sends 18 distinct pool jobs. Its generation 18 reuses generation 1's prepow and lane, while 16 intervening generations have different prepows. With grace zero, generation 1 is outside both the native last-16 and eligibility windows. The result validates for generations **1 and 18**, is ACKed and quarantined as `ambiguous_generation`, and produces no pool submit. This specifically guards against reporting a current proof as unique while overlooking an older cross-job alias.

The candidate remains offline until a separately reviewed physical comparison defines a bound, marker and recovery contract. The existing MCU and host have a 240-work limit, so an increased proof rate could reach that limit before the full hour. Preserve accepted difficulty per elapsed time, pool rejects, duplicate/quarantine counts and exact work/proof receipts in any comparison.
