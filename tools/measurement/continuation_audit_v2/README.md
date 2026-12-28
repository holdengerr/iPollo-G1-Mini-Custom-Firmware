# Standalone continuation auditor V2

The sealed V9 target package and the V1 auditor remain unchanged. This V2 fixes an **analysis-only** portability defect: a copied V1 script could construct a workspace-relative `outputs/g1m-custom-firmware/tools/measurement` path and fail to import `hour_v3_lib`. V2 bundles exact source copies of the project-owned `proof.py`, `wire.py` and package initializer adjacent to the auditor. It resolves that local directory explicitly even under Python isolated mode (`-I`), without using the current working directory, `PYTHONPATH`, a checkout path or device access.

Run from any directory:

```text
python3 -I audit_continue_v2.py RECEIPTS_DIR EVENTS.jsonl
```

`test_standalone_copy.py` copies only this source bundle into a temporary directory, runs an empty but complete audit with `python3 -I` from outside that directory, and confirms an explicit failure if a bundled dependency is missing. The test passes. An additional read-only invocation against the immutable V9 archive returned the same 49 committed work, 15 exact proof/ACK, 13 pool-accepted responses and three independently valid second proofs on the same uniquely matched work that the repository-local V1 auditor reported. The auditor still reports `restrobe_excluded=false`.

The V2 script SHA-256 is `9d23bb9ca28004f85cc56c2c4b1d1d3182b53fa0695b0ec028c72c8118986069`. Bundled `proof.py` is `c75312c2e49a92c2982e7be5913eaceef717a63933a11b684a9a7ab6e4a4387a`; `wire.py` is `af5fce60ef18074e66b5470af2883b6cbbe5c2fb7a33b99219bc61ebcef2c1c2`. These are source-only copies, not raw miner receipts.
