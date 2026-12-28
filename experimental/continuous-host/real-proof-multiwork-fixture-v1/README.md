# Two-work exact-proof host integration fixture

This **offline-only** fixture runs the merged [PR #24 host](../stale-reply-aggregate-cap-v1/) through a local pseudo-UART, a loopback fake pool and the repository's native proof gate and journal source. The two selected work headers in [vectors.json](vectors.json) are distinct. Each archived 42-edge proof validates against its own header and returned nonce, and fails against the other header. The file contains only those two pre-pow headers, nonces, edges and source frame digests; it omits captured pool credentials, target addresses, logs and session metadata. The source archive's `cmd00.frames` and `cmd04.frames` SHA-256 values were `6e98566194de1ab51044f412f3c484a3ef3409e1516108c0c63fad73a02823b6` and `7d925f586ae0a2f7cde6c85e6771b89f9c652535fd57bae8b2f15d8e9c9d80f2`.

`test_full_host.py` compiles the tracked C proof gate, lane-agnostic proof math, TCP relay, bounded reader and ledger helper with local `gcc`. It generates two small bounded Python process wrappers and a temporary **test-only host copy**. The only host-copy edits substitute the SHA-256 pins for the locally compiled ledger helper and test ledger supervisor. The committed host and MCU sources are unchanged. An external offline ARM Lua 5.1 runtime and `qemu-arm` are required to run the host exactly as a target Lua process; supply `G1_TEST_ARM_ROOTFS` and `G1_TEST_ARM_SYSROOT` as local paths. No target binary is published here.

Run each mode into a fresh output directory on a POSIX system:

```sh
G1_TEST_ARM_ROOTFS=/path/to/offline/rootfs G1_TEST_ARM_SYSROOT=/path/to/offline/sysroot python3 -B test_full_host.py positive /tmp/g1-proof-positive
python3 -B audit_capture.py positive /tmp/g1-proof-positive
G1_TEST_ARM_ROOTFS=/path/to/offline/rootfs G1_TEST_ARM_SYSROOT=/path/to/offline/sysroot python3 -B test_full_host.py wrong_work /tmp/g1-proof-wrong
python3 -B audit_capture.py wrong_work /tmp/g1-proof-wrong
G1_TEST_ARM_ROOTFS=/path/to/offline/rootfs G1_TEST_ARM_SYSROOT=/path/to/offline/sysroot python3 -B test_full_host.py duplicate /tmp/g1-proof-duplicate
python3 -B audit_capture.py duplicate /tmp/g1-proof-duplicate
```

The positive mode dispatches three work generations with two distinct pre-pow identities and submits two mathematically valid proofs. The wrong-work mode sends a proof valid for the other header; the host ACKs the received result and quarantines it without submission. The duplicate mode sends the same valid proof twice on fresh seeds for one header; the host ACKs both and submits only the first. The independent auditor reparses the saved CMD00, CMD04, CMD05 and fake-pool request/response bytes, checks frame CRCs and exact submitted nonce, 42 edges, job ID, height and job difficulty provenance against the two pinned vectors, then reruns the Cuckatoo32 proof math. All three modes require a final journaled ARM with zero pending deliveries. Raw local captures are bounded to eight pool request and response lines of at most 8,192 bytes, three CMD00 frames and two CMD04/CMD05 frames.

The host's seed comes from `/dev/urandom`, so fresh CMD00 frame hashes and timestamps may change while the pinned pre-pow/proof identities and pass/fail outcomes remain fixed. This is a deterministic **test assertion**, not a byte-reproducible runtime transcript. The fake pool password is the literal `synthetic`. Its acknowledgements are not real pool acceptances. This fixture does not establish physical execution of the merged host/MCU pair, sustained throughput, target storage or recovery, cold startup independence, power efficiency or profitability. No miner or LAN service is contacted; the only socket is local loopback.
