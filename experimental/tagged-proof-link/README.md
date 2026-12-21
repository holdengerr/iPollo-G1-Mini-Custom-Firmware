# Tagged proof link experiment

This C11 library tests a queue for two project-owned endpoints. A delayed acknowledgment can retire only the transmitted result with the matching session, generation and proof ID. A clean job invalidates older generations immediately. A non-clean update can leave eligible older results queued.

## Reproduce offline

On Linux with Python 3, GCC and the address and undefined behavior sanitizer runtimes, run from this directory

    python3 -B check.py

For the optional freestanding endpoint suite, install a bare-metal C toolchain with RV32I ILP32 headers and libgcc plus QEMU user mode. Supply the compiler name, for example

    python3 -B check.py --rv-cc riscv64-unknown-elf-gcc

The native checks run both suites at -O0 and -O2. They cover delayed and lost receipts, backpressure, replacement, retry limits, counter saturation, stale work, deferred verdicts, and byte loss or corruption at every offset of a synthetic work packet. The RV32I suite uses a test exit under QEMU. It omits the stream suite. All fixtures are synthetic. There is no serial port, ASIC, pool connection or installable image here.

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

## Adapter responsibilities

* Serialize foreground calls on each end. Never reenter from callbacks. Start on a known packet boundary. End the session on GL_ERROR, a damaged stream, transport overrun, ambiguous write, or incomplete frame timeout. A complete dropped frame may go undetected. Detected corruption stops dispatch to avoid treating embedded bytes as commands. Validate direction and session at the adapter.
* Keep an authoritative journal of pool connection, exact work, generation, launch confirmation, expiry, submissions and pool replies. Carry the latest clean cutoff on every job. Retry identical work using the original packet. A duplicate JOB can repeat STARTED without another launch. Before changing generation, resolve any held READY latch against the old work or record the uncertainty and prevent ambiguous attribution. A software generation alone cannot establish proof origin.
* Collect and clear one result only when a slot is available. Count observed READY polls separately from extractions. A full queue leaves the latch untouched. Preserve trace gaps, saturation and failed extractions. Record physical TX completion separately if send merely queues a complete packet. GL_IDLE from send means zero bytes consumed. Poll on a monotonic 32-bit tick often enough to avoid missed wraps. Each of four slots allows three total sends, then expires after another retry interval.
* The admission callback must check confirmed launch, work binding, proof validity, pool eligibility and durable duplicate state before accepting responsibility. Recheck eligibility before actual submission. ADMITTED is a host receipt. Only the pool can establish accepted work. BUSY withholds the ACK. Four pending deferrals can outlive remote expiry. If a fifth distinct deferral cannot be retained, end the session and reconcile the journal.
* The in-memory cache keeps 16 indexed verdicts plus four late dispositions for displaced results. It compares 176 bytes within a generation to suppress repeated admitted proofs while ignoring telemetry. An old ID outside retained history can receive STALE. Neither this bounded cache nor its counters replace a persistent journal or provide exactly-once pool delivery.

Hardware timing, electrical safeguards, recovery and sustained throughput remain untested by this experiment.
