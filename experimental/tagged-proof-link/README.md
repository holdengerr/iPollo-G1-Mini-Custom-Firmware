# Tagged proof link experiment

This C11 library tests a queue for two project-owned endpoints. A delayed acknowledgment can retire only the transmitted result with the matching session, generation and proof ID. A clean job invalidates older generations immediately. A non-clean update can leave eligible older results queued.

## Reproduce offline

On Linux with Python 3, GCC and the address and undefined behavior sanitizer runtimes, run from this directory

    python3 -B check.py

For the optional freestanding endpoint suite, install a bare-metal C toolchain with RV32I ILP32 headers and libgcc plus QEMU user mode. Supply the compiler name, for example

    python3 -B check.py --rv-cc riscv64-unknown-elf-gcc

Use `--rv-libgcc /path/to/libgcc.a` if the compiler selects a different instruction set for its default support archive. The optional QEMU run disables compressed instructions and hardware multiply/divide. Passing execution covers only the paths exercised.

The native checks run all four suites at -O0 and -O2. They cover delayed and lost receipts, backpressure, replacement, retry limits, counter saturation, stale work, deferred verdicts, and byte loss or corruption at every offset of a synthetic work packet. The RV32I suite uses a test exit under QEMU. It omits the stream, temperature and observer suites. All fixtures are synthetic. There is no serial port, ASIC, pool connection or installable image here.

## Version 1 packet layout

Offsets start at zero. Integers use big-endian order. All IDs are nonzero. Use a new session after reset or before a counter wraps.

| Offset | Contents |
| --- | --- |
| 0–1 | Prefix c3 71 |
| 2 | JOB 1, STARTED 2, PROOF 3 or ACK 4 |
| 3 | Zero except for ACK, which carries ADMITTED 1, STALE 2, INVALID 3 or DUP 4 |
| 4–7 | Session |
| 8–11 | Host generation |
| 12–15 | Oldest eligible generation for JOB and STARTED, proof ID for PROOF and ACK |
| 16 onward | JOB carries 260 bytes of work. PROOF carries 186 result bytes. STARTED and ACK carry no body. |
| Last two | CRC-16/XMODEM over byte 2 through the end of the body |

Lengths are 278, 18, 204 and 18 bytes respectively. Work and proof bodies retain an inner header and checksum. These checks detect certain transport errors. The link assumes trusted endpoints.

## Sending a proof from the queue slot

Use `gl_poll_parts` to deliver a 16-byte prefix, the immutable 186-byte slot body and a two-byte trailer to a single synchronous callback. It uses the same queue selection, retry, expiry and retirement rules as `gl_poll_tx`. Neither API changes the wire format. The segmented callback avoids a second full packet on the send path.

Return GL_OK only after taking responsibility for every byte. Return GL_IDLE only if no bytes were consumed. A partial or uncertain write must return GL_ERROR and end the session. Never reenter the link, mutate the slot or retain pointers after the callback returns. An adapter that cannot meet this contract needs separate ownership of pending data. The tests compare the segmented packet with the contiguous encoder and check the checksum against a bit-at-a-time implementation for every length through 278 bytes.

## Recording a full queue

The optional `history.h` adapter retains 32 physical rows. Forward every MCU trace callback to `gl_record_event` with its actual foreground turn. Keep one zeroed history per session and one serialized owner. Stop using the trace for attribution on append failure, a missed callback, a turn wrap or a sequence limit. The history adds its own storage and does not change the endpoint state.

Up to 32 consecutive full-queue READY and blocked pairs can share one row. The callback order, job, depth and exact turn must agree. The stored span counts callbacks, never proofs. A second poll in the same turn or a gap starts a fresh row. Other events retain individual rows.

Compare the next expected sequence with `gl_oldest` before reading. Record any missing range explicitly. Use `gl_copy_event` into separate storage for every retained sequence. Freeze a complete packet before its first byte leaves and advance the delivery cursor only after the entire packet is handed off. The history improves burst retention without increasing the rate at which a consumer drains events.

## Adapter responsibilities

* Serialize foreground calls on each end. Never reenter from callbacks. Start on a known packet boundary. End the session on GL_ERROR, a damaged stream, transport overrun, ambiguous write, or incomplete frame timeout. A complete dropped frame may go undetected. Detected corruption stops dispatch to avoid treating embedded bytes as commands. Validate direction and session at the adapter.
* Keep an authoritative journal of pool connection, exact work, generation, launch confirmation, expiry, submissions and pool replies. Carry the latest clean cutoff on every job. Retry identical work using the original packet. A duplicate JOB can repeat STARTED without another launch. Before changing generation, resolve any held READY latch against the old work or record the uncertainty and prevent ambiguous attribution. A software generation alone cannot establish proof origin.
* Collect and clear one result only when a slot is available. Count observed READY polls separately from extractions. A full queue leaves the latch untouched. Preserve trace gaps, saturation and failed extractions. Record physical TX completion separately if send merely queues a complete packet. GL_IDLE from send means zero bytes consumed. Poll on a monotonic 32-bit tick often enough to avoid missed wraps. Each of four slots allows three total sends, then expires after another retry interval.
* The admission callback must check confirmed launch, work binding, proof validity, pool eligibility and durable duplicate state before accepting responsibility. Recheck eligibility before actual submission. ADMITTED is a host receipt. Only the pool can establish accepted work. BUSY withholds the ACK. Four pending deferrals can outlive remote expiry. If a fifth distinct deferral cannot be retained, end the session and reconcile the journal.
* The in-memory cache keeps 16 indexed verdicts plus four late dispositions for displaced results. It compares 176 bytes within a generation to suppress repeated admitted proofs while ignoring telemetry. An old ID outside retained history can receive STALE. Neither this bounded cache nor its counters replace a persistent journal or provide exactly-once pool delivery.

Hardware timing, electrical safeguards, recovery and sustained throughput remain untested by this experiment.

## Optional temperature query

The standalone helpers in `query.h` let a host bound the age of one fresh read without synchronizing clocks. The base stream rejects kind 5. An adapter supporting the extension must dispatch it separately at a known frame boundary. Both ends start with zeroed state and the same fresh nonzero session. Serialize calls and discard the session on any error, ambiguous transfer or failed read.

* Record a complete ordinary sample first. Call `tq_issue` with monotonic milliseconds immediately before writing the 18-byte query. It uses the prefix above, kind 5, a zero flag, the session, an incrementing request number, its bitwise complement and the usual CRC. Call `tq_written` after the full write, before processing input. Allow one outstanding request.
* Call `tq_request` on a complete request. Finish any older report unchanged. For a pending request, call `tq_capture` immediately before acquiring a new sample. Bind that tag to the sample until the entire report has been sent, then call `tq_complete`. The helpers cannot prove sensor conversion time or physical transmission. The adapter must establish that the read reflects a measurement taken after capture.
* Reports begin with d5 77, version 1 (ordinary) or 3 (tagged), and type 1. Four big-endian 32-bit fields carry session, report sequence, sample turn and send grant turn. Next come two packed BCD bytes, an optional four-byte request number and CRC-16/XMODEM from version through payload. The sizes are 24 and 28 bytes. The first sample is at turn zero. Later samples follow the previous grant. Grants are at turn 1 modulo 64.
* Call `tq_sample` only on a validated complete report. Only a matching tag advances the lower time bound to the original issue time. Ordinary reports preserve sequence without renewing that bound. Poll `tq_tick` regularly even during silence and check `tq_observed` before relying on a match. At 1,000 ms from the last matched issue or a pending issue, the session fails even if a reply arrives then. A clock regression also fails.

This experiment assumes a trusted sensor adapter. It does not authorize work, change ACK state, or replace independent startup, sensor validity, temperature, fan, rail, watchdog and shutdown checks.

## Optional diagnostic reader

Use `obs_read` only on complete 56-byte records from a matching sender. The base stream does not dispatch them. Initialize a separate zeroed `obs_reader` with a nonzero session for each connection and serialize reads. A return of 1 permits consumption of the current report, 0 ignores a different session or replay, and −1 signals malformed input or misuse. Preserve the reader's sticky censor flag. A partial snapshot may return 1 without any usable counters.

The prefix is d5 76, version 1, type, session and packet number (both big-endian 32-bit). Bytes 52 and 53 carry gap and saturation flags. The final two bytes hold CRC-16/XMODEM over bytes 2 through 53. Types 1 and 2 contain one or two events. Each event carries sequence, turn, job and ID (big-endian 32-bit), then one byte each for event, depth, rescue count and verdict. Types 16 through 18 carry a common turn and event watermark followed by eight counter words per page. Only consume a complete, consistent set when `snapshot_ok` is set.

A type with the high bit set carries the first and last events of a run. The low seven bits count 3 to 64 callbacks. The sender must have recorded each callback in an uninterrupted alternating sequence of full-queue observations and blocks, with two callbacks per turn. A suffix beginning with a block can contain at most 63. The reader checks the endpoints and expands the run. It cannot establish that a sender sampled all intervening events. Reserve room for the entire report of up to 64 callbacks. Losing one packet can hide many events. Record gaps and outstanding tails separately. Repeated observations do not establish the number of proofs, and these records never authorize a submission or an ACK.

## Optional terminal receipt lookup

`gl_receive_with_history` takes the original receive arguments plus a read-only lookup callback and context. The original `gl_receive` still works without a journal. The callback runs only for an old result outside retained terminal history that has no live deferral. It must be bounded, serialized and free of side effects.

* Return `GL_OK` with the definitive session, result ID, generation, all 186 result bytes and terminal verdict. The host checks these against the incoming result, including telemetry. A matching record repeats its ACK without another admission attempt. A mismatch, invalid verdict or lookup error stops processing with `GL_ERROR` and no new ACK.
* Return `GL_IDLE` for an absent receipt. This preserves the existing stale disposition. Use `GL_ERROR` for uncertain storage. A pending write, an old session's data or a revoked provisional admission cannot authorize an admitted ACK.
* Keep the journal and launch history consistent for the full live session. A lookup cannot recover an event rejected earlier by a serial receiver after its launch record was overwritten. The application must recheck eligibility at submission time. Never interpret a repeated ACK as another pool credit.
