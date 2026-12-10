# Bounded prompt on a higher pool height

This separately versioned **source-only** candidate is based on the pinned [successful-reply host](../success-reply-receipt-v1/). It extends that host's existing higher-height prompt from renewed same-job work to any current work in the same pool generation. The only other source edit renames the dispatch reason to `new_height_prompt`. The source diff is in [HOST_DIFF.txt](HOST_DIFF.txt).

The prompt still requires a strictly higher height, a distinct pre-pow, logged-in pool state, initial ARM, no pending CMD01 or next ARM, and room under the work limit. The unchanged prompt rate is at most eight in a rolling minute, with at least one second since the current work and previous prompt. The normal 20-second changed-job dwell remains when the prompt bound is unavailable. No MCU image, ASIC access, clock, rail, proof validation, ACK, duplicate rule, pool submission or successful-reply capture is changed.

The motivating saved four-window audit counted 20 exact-work proofs quarantined for stale height. It does **not** show that earlier replacement would have prevented those late proofs or increased accepted work; a prompt can also interrupt useful search. Private saved work/proof/pool records and credentials are excluded from this package.

## Reproduction and limits

Run `python -B test_source_diff.py` and verify `SOURCE_SHA256SUMS` from this directory. The test pins the public parent and candidate hashes and rejects any change beyond the two named edits. Separate offline ARM Lua/QEMU extracted-branch tests passed 19 timing/guard cases. An independently reviewed, local six-case full-host PTY/fake-pool fixture exercised higher-height prompt, stale old-work result, one new-work fake submit, duplicate suppression, same-height and no-update controls, and the frozen-parent higher-height control. The fake proof gate checks a work tag rather than Grin math; the scripted pool reply is not server credit. Private fixture inputs and transcripts are excluded from this source package. These tests do not establish physical yield, electrical behavior or safe live staging.

This package is not a target image or deployment runbook. A later physical comparison needs separately reviewed staging, owner/rail/cooling/recovery checks and matched V6 control and candidate windows scored by credited difficulty per elapsed time. The prior hardware repair dispatch was rejected by automatic approval review and is not authorized through this source publication.
