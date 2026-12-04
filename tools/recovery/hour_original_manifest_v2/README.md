# Versioned hour original-only recovery manifest fix

This source package preserves the frozen hour V3 operator controller and its live receipts. `recover_hour_original_v2.sh` changes exactly one line in that controller: the Stage B root `SHA256SUMS` pin. The old literal had 66 hexadecimal characters and rejected the authenticated Stage B restore manifest. The corrected 64-character SHA-256 is `b7de56bb94ef2316a42cd636c44d7242af614fe7a4747f741f10e781ae01f0d1`.

`STAGE_B_SHA256SUMS.fixture` contains only hashes and file names extracted from the archived Stage B input tar; it contains no firmware binaries or credentials. `test_manifest_gate.py` checks its exact digest, the one embedded script pin, and the shell predicate against the old pin, corrected pin and an altered manifest. It does not run the recovery controller or loader.

Run from this directory:

```sh
python test_manifest_gate.py
sha256sum -c SOURCE_SHA256SUMS
```

On Windows the focused test uses WSL for the shell predicate. Passing this test qualifies the corrected manifest gate only; the controller's separate actor custody, stock image, service and recovery-health checks still apply. This package is source for a future reviewed operator package, not an active script on the miner.
