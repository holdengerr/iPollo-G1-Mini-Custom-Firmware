# Hour host: 40-second same-height changed-job dwell

This is a **separate offline candidate** from the exact hour-v3 host. `base_hour_v3.lua` is an unchanged source-only copy of the frozen hour host (SHA-256 `b9ed7d5d70c0ba2653e841cc0382ecd8cda1c2ce8e16825fffc96df883f0ecf8`). `custom_mcu_host_async_height_dwell40_v1.lua` is the candidate. Neither file is a staged operator package. No firmware, pool credentials, private run receipts or target configuration are included.

The candidate changes the minimum no-proof dwell only for a **new job at the same height** from 20 to 40 seconds. New-height replacements remain at exactly 20 seconds. The source rejects an inherited `G1_MIN_NO_PROOF_DWELL_SECONDS` other than `20`, so the comparison cannot silently change both thresholds. It emits one `effective_dwell_policy` event after parsing settings. The 60-second no-proof refresh and 30-second same-height proof grace retain their existing defaults and must be pinned at those values in any future live package. For a pending changed job, refresh cannot bypass the selected dwell; an unchanged job still follows the refresh rule.

The exact byte-level source delta is gated by `test_candidate.py`. It compares the candidate to a deterministic transformation of the pinned hour source, so proof verification, work framing, ACK, pool eligibility, reconnect behavior and limits must remain unchanged. The test also replays synthetic pool-job timelines and audits the repository's **synthetic** compact two-work fixture for an exact generation-2 proof match.

Run from a clean checkout with standard Python:

```sh
python3 -B experimental/continuous-host/hour-height-aware-dwell40-v1/test_candidate.py
```

Five checkout-local tests pass. A separate QEMU ARM Lua/PTy/fake-pool execution of this repository candidate also passed: same-height replacement at **40.07 s**, changed-height replacement at **20.05 s**, with one exact generation-2 proof, ACK and fake-pool acceptance in each case. It used a deliberately shorter 12-second refresh in the fixture to detect a dwell bypass; that is a test setting, not the proposed live setting. The QEMU replay requires the project-local extracted rootfs and native test helpers, so it is not needed for the checkout-local suite. These are modeled timing and fake-pool outcomes, not an ASIC performance result.

The immutable one-hour baseline recorded 37 difficulty-1 pool acceptances from 57 independently valid proofs in 3,600.090 seconds, with 20 valid local quarantines. It dispatched 149 work frames, including 92 changed-job replacements: 54 same-height and 38 new-height. A future comparison should hold the MCU image, electrical profile, proof gate, 60-second refresh, 30-second grace and host observation window fixed, then compare credited accepted difficulty per actual host hour, exact proof count, current/prior work attribution, quarantine reasons, height-change exposure, temperature, faults and stop-to-recovery time. The baseline does not predict a gain from this dwell change.

For any future deployment, use the separately versioned original-only recovery source at `tools/recovery/hour_original_manifest_v2`. Frozen hour V3's first closeout stopped before firmware transfer on an incorrect Stage B manifest literal; its successful corrected retry is separately documented. Do not reuse that frozen recovery script unchanged.
