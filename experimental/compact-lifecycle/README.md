# Compact FIFO lifecycle observer

This experimental C11 library measures a **synchronous, head-only FIFO** with up to 64 entries. It has no hardware access, firmware placement, queue policy changes, UART driver or pool logic. The foreground uses 40 bytes for counters and 40 for a frozen copy. Encoding needs a separate 48-byte buffer. Stack and caller storage are additional.

## Collect a segment

Start from a verified empty queue with both cursors zero. Bind a fresh nonzero session outside the recorder and call `cl_init` and `cl_begin` with the same initial generation. One foreground must own the queue, hooks and export. Interrupts must never modify them. Any independent writers require a different synchronization design.

1. Use `ll_check` with independently observed depth, next producer and current consumer at stable boundaries. Call `ll_poll` on each READY observation, `ll_extract` on a completed copy and `ll_enqueue` at insertion with the actual slot. A positive poll can repeat. If the generation that produced the proof is uncertain, pass `LL_UNKNOWN`. The reader tracks that uncertainty separately from the generation active during the copy.
2. Call `ll_tx_start` on selection and `ll_tx_done` only on completed transmission of that same head. Call `ll_retire` at actual removal on acknowledgment. The difference between first transmissions and retirements of sent entries is either zero or one. This invariant replaces per-slot sent flags. It cannot represent concurrent or out-of-order sends.
3. Use `ll_gap` on missed hooks, outside insertion or a disrupted operation. A positive READY poll at full depth immediately censors the segment, before a copy can overwrite a slot. Re-anchor only after a verified reset. A missing reset hook can invalidate all subsequent attribution.
4. Call `cl_capture` with `LL_OPEN` for a stable cumulative snapshot. On a complete reset use exactly one of `LL_WORK`, `LL_REBUILD` or `LL_MODE`. Only work replacement increments the generation. `CL_REPLACED` means a waiting snapshot was overwritten. `CL_STOP` ends capture. Drain the frozen copy once with `cl_take` before reusing the disjoint output buffer.

## Decode and account

Provide complete records to `cl_read` in serial order with external framing. A repeated last record adds no credit. A jump counts missing snapshots. Even a gap within one generation could conceal a rebuild. The reader excludes the affected segment through the next observed closure. Preserve invalid inputs and resolve conflicting records before trusting totals. `cl_finish` takes an independent final serial. Without that evidence the trailing coverage is unknown.

Only uncensored closures contribute once to totals indexed by reason. An unsent retirement or clear means the observer saw no completed transmission before removal. It cannot identify distinct valid proofs, prove receipt by the host, or establish pool eligibility or lost accepted work. A completed send followed by clearing also leaves host delivery uncertain.

All integers are big-endian on the wire. CRC detects accidental corruption.

| Byte offsets | Contents |
| --- | --- |
| 0â€“5 | D5 78 followed by a 32-bit session |
| 6â€“17 | 32-bit generation, serial and total poll count |
| 18â€“35 | 16-bit positive polls, extractions, enqueues, first sends, retries, sent retirements, unsent retirements, unknown origins and other origins |
| 36â€“45 | Single-byte peak, pending, fault, READY, staged, TX in progress, closed, reason, sent clears and unsent clears |
| 46â€“47 | CRC-16/XMODEM over the first 46 bytes |

## Reproduce

Run in this directory with Python 3, Linux GCC and sanitizers. On Windows, install the Linux tools under WSL. For the optional freestanding comparison install qemu-riscv32 on Linux and pass the path to an RV32I-capable GCC executable on the system running Python.

```sh
python3 -B check.py
python3 -B check.py --rvcc riscv64-unknown-elf-gcc
```

Native O0 and O2 check a deterministic 8,192-operation per-slot oracle, wrap, saturation, queue and ordering faults, corrupt frames, impossible transitions, gaps and all three closure reasons. Five synthetic records are independently checked for headers, serials, reasons and CRC. The optional QEMU runs exercise the recorder and compare encoded bytes to the native run. They cannot establish device timing or storage safety.
