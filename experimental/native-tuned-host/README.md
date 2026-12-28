# Native ARM mining with the installed tuned G22

**Status: demonstrated in short attended runs. Experimental. Not in any release.**

This is the current native ARM mining program. `r32` mined in session R36: 182 seconds, four accepted proofs for four different jobs, about 101 W. `r39` also keeps a private record of every job sent. It mined in session R44C: 182 seconds, six accepted proofs on four headers, and all nine jobs recorded. The older builds below are kept so that their results can be reproduced.

It mines with the G22 firmware already on the miner, which is derived from the factory image. The fully project-owned pair is [`custom-g22-r41`](../custom-g22-r41/README.md), which has never run.

Session names and build names differ. R9 to R44C are sessions on the miner, and `r12` to `r39` select a build.

These are the bounded R11B and R12 experiments. It replaces the Lua mining process while using the installed tuned G22 application and S29 power service. It does not install firmware, implement the G22 or replace electrical protection. Do not launch it as a standalone init service.

## Build and verify

From this directory under Linux with Arm GNU Toolchain 15.2.Rel1, hard-float Linux target, run the following with a fresh output directory.

```sh
CC=arm-none-linux-gnueabihf-gcc sh build.sh /tmp/native-build
cat /tmp/native-build/SHA256SUMS
```

The default build matches R11B.sha256. For R12 use `sh build.sh /tmp/native-r12 r12` and compare with R12.sha256. R12 changes the RAM staging directory and measures 230 seconds after the first dispatch instead of 130. The external operator still bounds the complete handoff and supervises restoration. These binaries alone cannot perform that role.

The analyzer brackets each observed window-word transition in seconds from first dispatch. Across contiguous valid observations it bounds the cumulative increment between two transitions using the outer and inner sample endpoints. Equal consecutive windows can hide a refresh. Never interpret the absence of a transition as proof of a stalled counter.

The pool preparation helper reads existing settings on the device and is separate from the four deployed files. Its output contains private credentials and must never be published. The connection uses the installed plaintext Grin pool dialect, numeric IPv4 and one login. No failover or automatic retries.

Use the following with a private copy of a session ledger and its .replies file side by side, owned by the caller with mode 0600 on Linux. This audit checks ledger structure, verifies the cycle again and matches accepted replies. It does not independently authenticate the pool.

```sh
qemu-arm /tmp/native-build/g1-tuned audit /absolute/path/to/tuned-SESSION
python3 analyze.py /absolute/path/to/export-directory
```

The analysis additionally needs one summary JSON, fields, graphs, status.txt and power.csv. The optional events file records ordered host boundaries. The result field is not a graph rate until its encoding and window are validated.

## Physical scope

One 130 s R11B run recorded six dispatches, four independently verified results and four matching pool accepts across two headers. The host acknowledged after RAM admission. A sudden loss of Linux can lose that work before ledger publication. An ACK write does not prove MCU retirement. The event log is bounded and exported after UART closure. A missing trailer or dropped rows limits coverage. Hardware extraction, READY, internal queue occupancy and first transmission are not visible in this configuration.

The runtime requires the reviewed temporary owner handoff, private RAM directories, full monitored cooling and an independent operator watching the first active transition. Initial handoff checks both clock holds, both restart timers, a sensor countdown reload and the installed application identifier. Another owner suppresses the original guard temperature path. The service therefore watches the RAM sensor, UART health, engine and fan readings. This is Linux-dependent supervision. No host-loss guarantee or unrestricted unattended deployment follows. All evidence in RAM must be exported before reboot.

## R22 supervised native stop

Build with `sh build.sh /tmp/native-r22 r22` and compare all four hashes against R22.sha256. The binary requires the operator's original boot uptime in whole seconds in the private staging directory entry file. At first work it reserves ten seconds between normal completion and the 257 s outer limit. It rejects late entry. The external supervisor scheduled a normal S29 stop about 120 s after the first positive graph observation, before the internal 210 s active limit.

Four audited accepts on four headers preceded a successful service stop. The tested binary returned 71 after the request. That build groups loss of run permission with receipt and ledger faults, so the engine exit cause remains ambiguous. See [physical results](https://github.com/holdengerr/iPollo-G1-Mini-Research/pull/42). Retain independent supervision. No guarantee of a stop after Linux loss follows.

## R24 sampled progress

Build with `sh build.sh /tmp/new-r24 r24` and compare all five hashes with R24.sha256. R22 retains its original exit handling. R24 separates observed release, lost permission, receipt and ledger faults. The scheduled stop still requires independent confirmation.

The optional g1-phase observer requires the active native PID, the installed tuned G22 and the same supervised RAM environment. Each invocation schedules ten observations 100 ms apart. A busy shared bus or late slot leaves a gap. Each sample gives PID, slot, host start, MCU tick, raw graph count, phase, countdown word, MCU tick and host end. Host times use monotonic milliseconds. Reads are sequential. Repeated values can conceal activity between reads. The observer neither diagnoses a reset nor changes recovery thresholds.

## R30 — pool notification and graph timing

Build with `sh build.sh /tmp/new-r30 r30`. Compare all five hashes against R30.sha256. The supervised RAM path is specific to this build. The observer and operating limits follow R24. No change to the clean-work policy, ACK path or tuning.

For a single exported session run `python3 -B replacements.py SESSION_DIRECTORY` and `python3 -B analyze.py SESSION_DIRECTORY` with assertions enabled. The separate receipt audit is still required. The pool_policy row is keyed by session and assignment. Its high 32 bits hold the height. The low bits record field present (1), true (2), first assignment (4), zero job ID (8), changed height (16), full eligibility table (32), template (64) and repeated live job ID (128). Omission does not establish permission to submit old proofs.

The transition calculation excludes a write that straddles a sampled change, an observation gap over 300 ms, a skipped counter value or a competing dispatch. Brackets include host millisecond truncation. The first counter increment after the host begins a write cannot identify which assignment produced it. Treat these as timing bounds only. The analysis leaves older runs without pool_policy explicitly unobserved.

## R32 — watchdog and governor observations

Build with `sh build.sh /tmp/new-r32 r32`. Compare all four hashes against R32.sha256. Use the same slow sampling as the R31B control. This package does not include the fast phase observer. The installed tuned G22, original thermal checks, cooling and operator stop limits remain required. No changes to the recovery policy.

For each active observation the read-only probe records the cumulative watchdog word, the word containing the recent watchdog byte, then the cumulative word again. These fit inside the existing graph and timer observation window. The new recoveries file records PID, start ms, total, recent word, repeated total, end ms. All times use target Linux monotonic milliseconds. A matched total cannot guarantee an atomic snapshot.

Run `python3 -B governor_windows.py SESSION_DIRECTORY` with assertions enabled. Pair by the same PID and exact graph time bracket. Exclude inconsistent or regressing total counts from recovery attribution. The output separates governor countdown rises from ordinary recoveries and work replacement. The descriptive throughput groups include one neighboring sample interval on each side, with overlapping categories marked mixed. Quiet windows exclude these events and their neighbors. A zero graph delta alone gives no recovery identity or measurement of idle time.

## R39 — retain work even when no result returns

This optional build first ran on December 28, 2026, in session R44C. Use a new output directory and the compiler above.

```sh
sh build.sh /tmp/native-r39 r39
cmp R39.sha256 /tmp/native-r39/SHA256SUMS
```

The host retains up to 256 attempted job writes in memory. After closing the UART, it writes a private mode 0600 `.work` file beside the ledger. A crash before export can leave no file. Keep the file and the associated ledger private.

The first line identifies the session, row count and overflow flag. Each row records the pre-write Linux monotonic timestamp in nanoseconds, generation, pool assignment, signed write result and intended 260-byte frame in hexadecimal. A full write confirms host handoff only. Bytes 4–241 contain the header and 242–249 contain the starting nonce after lane selection, in wire order with zero-based offsets. The last line must be `END`.

Run `python3 -B analyze.py SESSION_DIRECTORY` with assertions enabled and check for `work_coverage`. Missing coverage is unknown. On sessions with complete dispatch events the analyzer checks every write, CRC and matching ledger frame. A job without a ledger row may have produced no proof or lost one upstream. There is no evidence of a missed proof from that absence alone. Run the independent receipt audit separately.
