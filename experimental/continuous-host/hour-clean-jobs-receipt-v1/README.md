# Hour-v8 clean-jobs receipt profile

Source-only observational candidate. **No operator package or live attempt is included.** The frozen hour-v8 host is supplied from outside this repository and verified by SHA-256 before deterministic reconstruction.

The two source edits classify the incoming Stratum `clean_jobs` flag as `true`, `false`, `missing` or `other`, then add the enum and `notice_monotonic_ns` to the existing `pool_job` event. The existing `monotonic_ns` and new notice timestamp use the same sample. The new event contains only job ID, height, difficulty, pool generation, flag class and timestamp; it does not publish the raw pre-pow, full notification or credentials. `other` retains the fact that a non-boolean value appeared without logging it.

The receipt field is not used by work scheduling, grace, proof validation, duplicate handling, ACK or pool submission. A future policy change should separately qualify clean semantics and pool validity beyond the existing 30-second window.

## Offline reproduction

Run from any checkout, passing a separately saved frozen hour-v8 host Lua and an external ARM Lua 5.1 rootfs:

```powershell
python -B build_candidate.py --base <frozen-hour-v8-host.lua>
python -B test_candidate.py --base <frozen-hour-v8-host.lua> --lua-rootfs <arm-lua-rootfs>
```

`build_candidate.py` refuses a base hash mismatch and checks the generated source against the checked-in candidate and pinned hashes recorded in `PINS.json`. `test_candidate.py` checks exactly two source hunks, verifies the deterministic build, and runs the extracted actual Lua parser and event expression under QEMU for true, false, missing and non-boolean flags. It also checks full-source Lua syntax and that the event does not contain raw job or credential fields. These are source/runtime-unit checks, not a physical mining result.
