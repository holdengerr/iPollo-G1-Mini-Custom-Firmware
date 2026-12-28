# Offline epoch supervisor contract

This module ports the reviewed v4 bounded transition core into the public repository. It has **no hardware adapter, loader command, network client or miner address**. It is a control contract for a future, separately reviewed adapter; do not use it to run a production miner.

`run_one()` requires an exclusive adapter context, pinned image and host hashes, a settled prior ledger epoch with final ARM and zero pending deliveries, a fsynced transition intent, an exact loader CRC/verify receipt, and a settled new ledger epoch after the bounded host exits. It checks pool reconnects against the journal's per-record hashes and HEAD chain. Each `P` record must advance by one, there may be at most 16, and the terminal `O` must match the final status. A failed load, unknown delivery or interrupted intent blocks the next transition. The source cap remains 1024 work items; an adapter can select 260 for a bounded run.

The test suite uses only tiny local synthetic files and a fake adapter. It does not use archived receipts, public pool connections, a native target binary, or source files from another checkout. Tests exercise two epochs, clean and failed loader/host transitions, duplicate and stale states, 16/17 reconnect boundaries, malformed and corrupted journal records, and deterministic fixture bytes.

Run on a POSIX filesystem with directory `fsync` support, for example WSL:

```sh
python3 -B -m unittest discover -s experimental/epoch-supervisor-offline-v1 -p 'test_*.py' -v
```

Windows Python cannot use this implementation's directory `fsync` and is not a supported test runtime. The code has no target entrypoint by design. A target adapter would still need to bind the exact ledger root and status snapshot, close path-based image time-of-check/open races, establish actor and cooling ownership, qualify reset/reload and first custom fetch, prove safe ASIC/UART drain, and handle JFFS2 durability and unknown real-pool delivery. An offline terminal ARM record alone does not establish these physical facts or sustained accepted work.
