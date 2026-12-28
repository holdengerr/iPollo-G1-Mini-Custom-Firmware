# PR24 host paired to reviewed parser v2 image

**Source-only experimental successor. Physical qualification HOLD.** This file is the exact PR24 host `custom_mcu_host_stale_cap_v1.lua` with one image SHA assertion replaced. The source pins the reviewed parser-v2 application SHA-256 `b8ba7b2aadcd0acca46625489dd10f2c3afb6cb7cef68cebda31730786c206ff`. Its ACK, pool, journal, fault and recovery behavior are byte-identical to PR24. See `SOURCE_DIFF.txt`.

Run `python -B test_source_contract.py` here to verify the parent SHA, child SHA, one-line replacement, file allowlist and source hashes. Pair this host only with the exact application produced by `../../g22-parser-recovery-v2/build.py`. The local 260-work fake-pool replay is offline evidence, not a physical performance or timing claim. This package neither loads firmware nor contacts the miner.
