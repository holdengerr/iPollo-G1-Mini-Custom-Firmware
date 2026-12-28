# Source-only publication allowlist

Only these files belong in this versioned package:

- `.gitattributes`
- `README.md`
- `SOURCE_ALLOWLIST.md`
- `SOURCE_SHA256SUMS`
- `custom_mcu_host_continuous_reconnect_v1.lua`
- `test_reply_parser.lua`

The reviewed Lua is copied exactly. The v2 ledger source, builder and SHA
sources remain in `../known-stale-reply-v1/`; do not copy them or any compiled
binary, raw test capture, vendor firmware, credential or local controller file
into this package.
