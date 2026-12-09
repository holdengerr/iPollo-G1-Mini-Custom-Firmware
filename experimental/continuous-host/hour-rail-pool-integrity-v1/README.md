# Rail-paired host and pool-reply integrity candidate

This is a **source-only, offline** addition for the open continuous-pipeline pull request. It is not a firmware release or a deployment permit. The base Lua host is the pinned rail-paired host from the reviewed 20-minute candidate (SHA-256 `c292753936186f76ce84e66dda33888c8ba9c68bee3a9a7ed3b8737acc21b1c3`). It remains available unchanged as `custom_mcu_host_rail_pair_v2.lua`. The versioned `custom_mcu_host_pool_reply_integrity_v1.lua` has SHA-256 `856d84f6f943c3f572f0c04e740af1238790252fc6672012f2e9f9c482cdbc2a`.

The [exact diff](HOST_DIFF.txt) changes only how an already pending pool submit is **recorded as accepted**. The base host checks `result="ok"` alone; the candidate also requires no substantive error, method or params field. This prevents a contradictory response from inflating accepted-work accounting. It does not change the UART work/ACK path, proof validation, job policy, duplicate suppression, rail checks, or ASIC configuration. It does not resubmit a rejected or malformed response.

## Validation and evidence limit

Run `python3 test_source.py` in this directory. It checks both exact source hashes, reconstructs the candidate from the base using the single anchored replacement, verifies `HOST_DIFF.txt`, and checks a six-file publication allowlist and SHA-256 manifest.

The deeper test ran the actual ARM Lua host under QEMU with a local pseudoterminal and fake pool using a privately saved four-work proof fixture. Its test source is retained in the local engineering workstream `outputs/parallel-engineering/host-source-pipeline-next/` and is deliberately absent here because that fixture and its run archive are not publishable. The pinned harness SHA-256 is `80bbb820c441ded4f5a85af3cdeab7d3aa04ca274f129c79a230db926ed3a143`. Five cases passed: the base misclassified a conflicting `result="ok"` plus non-null error; the candidate recorded a clean null-error reply as accepted and conflicting-error, mixed-method and rejected replies as not accepted. For the clean reply, `rejection_text` was empty; the conflicting error retained its encoded detail. These are modeled pool responses, not evidence that the production pool ever sent a conflict or that accepted shares increased.

The base host source is pinned by the 20-minute engineering package; its live use and performance claims belong to independently archived run receipts outside this repository. The 20-minute wrapper and staged MCU image are kept as separate frozen artifacts. This folder contains no original/vendor firmware, helper binaries, raw UART frames, proof/nonce/work bytes, pool configuration, credentials, private network address or live run archive.

## Scope in the pull request

Keep this folder versioned under `experimental/continuous-host/` beside the existing source-only profiles. A later hardware pairing requires a reviewed image/host pin, health and recovery gate, and one operator. This source fix alone is an accounting correction and does not retire the original loader or early stock startup dependency.
