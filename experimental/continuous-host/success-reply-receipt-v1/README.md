# Bounded successful pool reply receipts (offline source)

This version copies the reviewed host candidate built on [reply-envelope-v3](../reply-envelope-v3/). It preserves the existing work dispatch, proof validation, ACK, submission and durable ledger decisions. After the ledger has classified a reply for the exact pending submit ID as successful, it can save the original reply line plus LF in the private run directory and record its SHA-256, byte count and envelope shape in the existing response event. Capture failure leaves the submission decision unchanged.

The raw capture gate accepts only a short ASCII JSON object with unique keys from `id`, `result`, `error`, `jsonrpc` and `method`. Values must be the pending numeric ID, `result:"ok"`, optional null error and optional fixed protocol fields. It rejects unknown keys, escapes, duplicate keys, controls and lines over 512 bytes. The run is limited to 64 receipt files and 32,768 total receipt bytes. The files are private evidence; do not commit or publish them.

`SOURCE_DIFF_FROM_V3.txt` shows the three source hunks. The host file is byte-identical to the independently reviewed candidate, SHA-256 `d1d96512637637790727603053837d82f0477fe9e8df89483b15b1f772576110`. The prior v3 host remains unchanged. A direct `wb` write could overwrite a pre-existing file with the same submit ID; a fresh, owner-checked run directory is required, and a later exclusive-create version would improve custody. Normal durable submit IDs increase across reconnects.

## Offline checks

Run the two included Lua tests under Lua 5.1 with `luci.json` available:

```sh
lua test_reply_parser.lua custom_mcu_host_continuous_reconnect_v1.lua
lua test_safe_raw.lua custom_mcu_host_continuous_reconnect_v1.lua
sha256sum -c SOURCE_SHA256SUMS
```

The reviewed ARM Lua 5.1/QEMU checks passed 23 reply-parser cases and 3 allowed/13 rejected raw-gate cases. A separate synthetic 16-work PTY/MCU/fake-pool replay returned 15 classified successes and 15 matching private receipt hashes; its credential-safe aggregate is `SYNTHETIC_REPLAY_RESULT.json`. That replay does not establish a physical ASIC proof, a real pool acceptance or a mining gain.

This package is source only. It includes no firmware image, compiled helper, target configuration, credential, raw work/proof frame, pool reply line or private run archive. Integrating it into a target stage requires separately versioned image pins, capacity accounting, recovery review and a physical qualification. A host-observed success envelope alone does not prove that a server credited a share or that the proof came from the ASIC.
