# Journaled prompt-replacement host and observation ledger (offline source)

This source-only package combines a finite indexed submission journal with an end-of-window `O` observation record and a host policy that renews the same job after a proof, then permits a bounded prompt replacement by a strictly higher-height job. It is a research candidate for the G1 Mini continuous-mining feature branch. It is **not** a target-admitted host, a firmware image, a recovery procedure, or evidence of a mining gain.

The feature branch already carries the indexed journal source. This package supplies a separately versioned host and the `O`-record journal variant for review. [SOURCE_ALLOWLIST.md](SOURCE_ALLOWLIST.md) lists the exact proposed publication files. No raw work/proof frames, host event receipts, compiled binaries, vendor firmware, credentials, machine-specific controller paths or private runbooks are included. The Lua source contains ordinary target runtime paths (`/dev/ttyS1`, `/proc/uptime`, `/tmp`) and requires externally supplied pinned helpers and private pool configuration; those are not credentials in this package.

## Source behavior

The host retains exact-work proof attribution, prompt CMD05 ACK, duplicate quarantine and a native journal reservation before a pool submission. At the finite host-window end, it requires the final ARM witness, empty local host receive/partial-line buffers, settled pending submits and confirmed relay retirement before calling the journal's `observe` command. The journal commits `O` under the same lock and hash chain, including the expected next ARM generation and raw word. A missing O makes the next real epoch hold. **O is an observed software checkpoint, not proof that the ASIC, MCU UART FIFO or all delayed results are drained, and it does not permit signature compaction.**

The renewal policy is narrow: after a proof, the same full job key may be renewed with a new seed only within the same pool generation. A strictly higher-height job with distinct pre-pow can replace that opportunistic renewal after the default one-second minimum, before the ordinary 20-second changed-job dwell. At most eight such prompt replacements are allowed in a rolling 60-second source-time window. Normal changed-job dispatch remains subject to its dwell. These policy values are offline control choices, not measured ASIC-optimal settings.

The journal remains finite at four 4,096-record segments (16,384 records total). An `O` consumes one record. Exact signature history is retained until the cap; unknown delivery and incomplete epochs hold rather than self-heal. The host pins a specific source-built MCU image SHA, a specific ARM journal binary SHA and a bounded supervisor SHA. A different toolchain build or runtime pair requires a separately reviewed repin. The `O` ledger built here with the established ARM compiler reproduced the host's pinned helper SHA-256 `2cd438293fa29cc2e77296cab20003cc5f61aff76be5905685b45d81c62b5f04` offline.

## Reproduce source checks

On Linux or WSL with GCC and Python 3:

```sh
python3 -B test_observation.py
sha256sum -c SOURCE_SHA256SUMS
```

`test_observation.py` compiles the native ledger into a temporary directory and checks O shape, pending-delivery refusal, chained status, next-epoch admission, corrupt/torn record holds and a missing-O restart hold. For an optional ARM/QEMU repetition, set `G1_ARM_CC` to a compatible ARMv7 hard-float GCC and put `qemu-arm` on `PATH`; the same command builds and exercises both native and ARM binaries. `build.py OUTPUT [--arm]` builds only from included C and SHA sources into a caller-selected output. No executable is published.

The complete host fake-UART/fake-pool integration and its saved local receipts are maintained outside this public package. Those tests demonstrated one synthetic renewal→higher-height replacement with reservations before two fake submissions and a committed O, one duplicate proof ACK/quarantine with one submit, and a missing-final-ARM hold without O. Their proof gate used an exact-work SHA tag, not Grin mathematics. They do not prove physical replacement timing, real pool acceptance or sustained accepted work. Target storage/JFFS2 durability, unknown-delivery recovery, cooling/rail ownership, source-loader first fetch and authenticated access remain separate qualification gates.
