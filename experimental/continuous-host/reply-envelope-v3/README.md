# Optional fixed fields on successful pool replies (offline source)

This package versions the host source from
[known-stale-reply-v1](../known-stale-reply-v1/) after the public base merge.
It changes one response-parser hunk. A success reply for an **exact pending
submit ID** may now include `jsonrpc="2.0"` and `method="submit"` as optional
fixed fields, with `result="ok"` and a null or absent `error`. Unknown fields,
wrong fixed values, conflicting results and non-null errors still hold the
submission reservation. Existing plain `false/null` and exact `-32503` stale
error handling is unchanged.

The full Lua file is byte-identical to the separately reviewed v3 offline
candidate, SHA-256
`e90ffcd67b74eb61ebf36f81a3cf6dcee78f7af9b8d593d564d175d22f3b92ca`.
The change from the public v2 Lua is one localized hunk inside
`clean_submit_reply`. It introduces no new journal class. Reuse the unchanged
source and build instructions for `epoch_segmented_observe.c`, `sha256.c`,
`sha256.h` and `build.py` from the linked v2 package; they are deliberately
not duplicated here. The host retains the v2 ARM journal-helper binary pin.

## Focused source check

The parser test needs Lua 5.1 with `luci.json`, as on the target or under an
equivalent ARM/QEMU sysroot:

```sh
lua test_reply_parser.lua custom_mcu_host_continuous_reconnect_v1.lua
sha256sum -c SOURCE_SHA256SUMS
```

The parser test covers 23 minimal and fixed-envelope positive cases and
malformed or contradictory replies. A separate offline PTY/fake-pool review
exercised the actual host for six 16-work cases, including an unknown-field
negative and no-reply hold. Those raw receipts are intentionally excluded from
this public source package. They are synthetic and do not prove the current
production pool's wire format, ASIC proof origin, accepted shares, a 1,024-work
v3 replay, or a mining gain. The public source is **not** a target deployment
or recovery package. No firmware image, helper binary, raw work/proof frame,
credential, private runbook, or machine-specific path is included.

The local `.gitattributes` preserves exact reviewed bytes through checkout.
See [SOURCE_ALLOWLIST.md](SOURCE_ALLOWLIST.md) for the publication boundary.
