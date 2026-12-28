# Source-only publication allowlist

The reviewed implementation bytes are `custom_mcu_host_continuous_reconnect_v1.lua`,
`epoch_segmented_observe.c`, `sha256.c`, and `sha256.h`. The first two must
match the independently reviewed offline candidate exactly. The portable
builder and focused tests are included for reproduction:

- `build.py`
- `test_observation.py`
- `test_stale_ledger.py`
- `test_reply_parser.lua`
- `README.md`
- `.gitattributes`
- `SOURCE_ALLOWLIST.md`
- `SOURCE_SHA256SUMS`

Only these files belong in this package. Do not add compiled helpers, test
captures, miner files, private pool configuration, credentials, firmware
images, or local machine-access instructions.
