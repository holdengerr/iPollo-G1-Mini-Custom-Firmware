# Experimental host scheduler

This directory builds a Linux C library and an offline test executable. It contains no miner service entry point, connection setup, pool credentials, device adapter, firmware image or physical recovery procedure. It is independent of the shipping miner. Do not link other experimental copies of these protocol objects into the same binary.

## Reproduce the checks

From this directory on Linux with Python 3, GCC, binutils, POSIX threads and the address and undefined behavior sanitizer runtimes, run

```sh
python3 -B check.py
```

The test builds in a temporary directory. It uses local pipes and Unix socket pairs, a simulated clock, synthetic status and health evidence and two exact fixture work/result pairs. Only the test executable links the fixture matcher. It checks scheduling and attribution. It cannot establish proof validity, hardware safety, wire timing, productive uptime or mining performance.

For static Cortex-A7 tests, install a Linux hard-float GNU ARM cross toolchain, including its static runtime, and QEMU user mode. Pass the compiler prefix including the trailing hyphen, for example

```sh
python3 -B check.py --prefix arm-none-linux-gnueabihf-
```

To create an uninstrumented static archive in a new file, run

```sh
python3 -B check.py --archive libg1scheduler.a
```

The archive accepts the same optional cross toolchain prefix. It deliberately leaves `g1_stage_d_cycle` unresolved. The consumer must link an independently validated implementation of the [declared interface](../continuous-host/batch-verifier-v2/stage_d_host_math.h) that supports the selected lane and uses the same verifier inputs. The historical lane-two-only implementation is incompatible with the lane-one work format here. Never link the fixture matcher into an application.

## Ownership and limits

* One serialized foreground owner drives [nr_once](src/reactor.c) and supplies nonblocking descriptors and independent health evidence. The caller owns connection establishment and descriptor lifetime. A connection change invalidates old work, discards a partial pool line and leaves unresolved sends unknown. The caller must continue servicing deadlines during silence.
* [Admission](src/admission.c) keeps the exact generation, assignment, work, deadline, pool and difficulty. It checks the selected proof before comparing other generations. Within that call, a successful verification can be reused for an equal 238-byte header and equal lane byte of the same proof. Each generation still needs an attribution decision. An ambiguous assignment cannot be submitted.
* The 240 launch records cover the controller limit. The outer [supervisor](src/supervisor.c) still permits at most 20 launches within 60 seconds including setup. No long-running operating profile is enabled here.
* [Storage](src/proof_ledger.c) has a single writer and bounded capacity. Use an exclusive private directory and a fresh session. The host waits for persistence and rechecks eligibility. A displaced terminal result can replay its receipt without a second submission. An unknown pool outcome cannot be inferred from a ledger row.
* [Pool output](src/pool.c) keeps a row outstanding until a definitive send or suppression. The [final gate](src/reactor.c) checks input again after permission and eligibility checks. If input is ready before the first send attempt, the foreground discards the serialized line, retires the unused request ID and leaves the row subject to its original deadline. After processing input it rebuilds the submission only if eligible. Any attempted short or uncertain write is terminal. A superseded launch at the final gate also stops the session. A poll and a write are separate operations. Input may still arrive between them.
* A failed guard requires independent stopping, cooling and recovery. A test callback, a counter or a successful local write cannot prove a physical stop. No host input should be treated as fresh without qualifying its timing and provenance.

## What the test exercises

[The scheduler fixture](tests/schedule.c) drives 16 and 17 launches using distinct notifications and accelerated 12 ms seed refreshes. The accelerated interval is a synthetic test parameter. It covers delayed results, backpressure after admission, clean cutoffs, repeats and a reconnect with a second credited assignment. Reported credits are simulated. The output includes separate counts for immediate writes, rechecked sends and suppressed work.

[Fault injection](tests/faults.inc) forces a 13-byte prefix write, expires a deadline during final checks and delivers a superseding job while a launch is being checked. The test marks the first successful input poll in a temporary copy of the reactor. Complete notifications and 14-byte prefixes arrive in the subsequent evidence callback. Neither path can write the old submission immediately. The library build uses the original source without this marker.

The repeated deferral check leaves an earlier sent request outstanding. Two intervening notifications must not extend the original deadline or generate a second submission. Only the already sent request is unknown at expiry. The result-ID retries in this public suite are still in the fast cache. This test does not cover terminal journal lookup after cache displacement.

## Optional storage during core reads

For an asynchronous ledger, setting `rail_stage` on the zero-initialized reactor before service permits one preview of the pending proof per active core read. The default is off. The owner checks input first. The preview can request a local append while serial output waits for the rail reply. Worker completion alone cannot release the row. The normal receiver rechecks eligibility before publishing a verdict, acknowledging the proof or allowing submission.

Preview verifies the proof on the foreground thread. The normal release path can verify it again. A later cutoff, reconnect or expiry can leave a revoked row consuming a ledger slot. A late verification or sync can still miss a deadline, even when bytes reach storage. Keep independent stop and recovery protection in place. No timing allowance changes.

The [storage tests](tests/stage.c) call the helper directly with synthetic work. They check the pending head, receipt cache and accounting before release, then exercise admission, clean replacement, reconnect, expiry, duplicates, invalid and ambiguous results and synchronous storage. They do not exercise the reactor branch or establish physical timing.

With both `rail_stage` and `rail_next` enabled, the owner may also preview one queued successor after the first append completes. The first row enters the duplicate indexes but remains hidden from pool submission and receipt replay. Each proof still requires a separate final decision. The oldest acknowledgment deadline stays in force until the queue empties and the last acknowledgment drains.

The [paired tests](tests/paired.c) hold and fail the writer in a temporary directory. A waiting second write allows a completed first proof to proceed. A failure already available to the controller stops both before release. A later failure cannot undo a previous release. The tests also cover collisions, replay, expiration, replacement and reconnects. These options are off by default.
