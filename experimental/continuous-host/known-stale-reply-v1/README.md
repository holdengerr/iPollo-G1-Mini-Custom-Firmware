# Continuous host with a known Grin stale-reply path (offline source)

This source-only package versions a continuous-mining host and its finite,
segmented submission journal. The host's stale-response change is narrow: an
exact reply for a pending submission with numeric error code `-32503`, message
`Solution submitted too late`, and a null or absent result becomes a known
negative response. The reply may include the original Grin server's fixed
`jsonrpc="2.0"` and `method="submit"` fields. Other error shapes, missing
replies, and unknown delivery still hold the pending journal reservation.

The journal accepts the truthful `stale-32503` input class and records the
existing `R ... F` negative disposition. The host writes the full stale reply
line to a bounded, ID-named run file, records its SHA-256, confirms journal R,
then emits the stale subtype and submit ID in its event stream. An accepted
share is counted only for the existing `ok/null` response shape. The host
still deliberately rejects a successful response carrying `jsonrpc` or
`method`; this package is **not** general direct-Grin-node response support.

The host also includes the separately reviewed bounded UART capture budget,
prompt work renewal, exact-work proof attribution, duplicate quarantine,
same-job reconnect gate, and terminal ARM/O observation. Those features have
their own local offline evidence. No source here proves a physical ASIC proof,
production-pool acceptance of an older same-height job, continuous operation,
or a performance gain. The host pins a particular MCU image, ARM journal
helper and ledger supervisor; it is not a standalone target deployment or
recovery package. No binary, vendor firmware, raw work/proof frame, pool
credential, controller runbook, or test capture is included.

## Reproduce the source checks

From this directory on Linux or WSL with GCC and Python 3:

```sh
python3 -B test_observation.py
python3 -B test_stale_ledger.py
sha256sum -c SOURCE_SHA256SUMS
```

`build.py OUTPUT` compiles the journal into a caller-selected output path.
With `G1_ARM_CC` set to an ARMv7 hard-float compiler, `build.py OUTPUT --arm`
builds the target variant. The host's embedded helper SHA-256 is an exact
binary pin; a different toolchain build needs a reviewed repin before use.
The focused Lua parser test requires the ARM Lua 5.1 runtime with `luci.json`:

```sh
lua test_reply_parser.lua custom_mcu_host_continuous_reconnect_v1.lua
```

Use the target's Lua 5.1 environment or an equivalent QEMU sysroot; ordinary
desktop Lua without `luci.json` is not sufficient. The parser test exercises
15 accepted, rejected and malformed response shapes. The native C tests
exercise journal O and known-negative R, including duplicate and wrong-ID
holds. Integration receipts and synthetic 16-work fake-pool runs are retained
outside this public source tree. A corrected 1,024-work synthetic replay and
current production storage, rail and first-fetch qualifications are separate
gates; this package must not be described as live qualified.

See [SOURCE_ALLOWLIST.md](SOURCE_ALLOWLIST.md) for the exact public files and
[SOURCE_SHA256SUMS](SOURCE_SHA256SUMS) for their hashes. The local
`.gitattributes` preserves the reviewed source bytes through Git checkout,
including the mixed line endings inherited from the reviewed candidate.
