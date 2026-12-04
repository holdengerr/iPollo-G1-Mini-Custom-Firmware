# Hour-v8 bounded CMD04 resend

This source-only profile tests one byte-exact resend of the already captured 186-byte CMD04. It uses the original hour-v8 watchdog interval of 131,072 READY-low turns and leaves work construction, result capture, clock/rail setup, and command admission in their existing paths. The rebuilt fixture still relies on the original-compatible loader and stock early startup. The authorized external evidence workspace supplies those inputs.

After the first SEND callback succeeds, the wrapper copies the entire frame, including telemetry and CRC, into private runtime SRAM. While the same generation is `ACK_PENDING`, two newly serviced Timer3 events permit one resend. Two more events without ACK stop the candidate. Each window has an independent ceiling of 262,144 foreground turns if its events do not arrive. The foreground drains RX and accepts an exact ACK before its retry check. A successful resend keeps the existing witness contract. The interval is bounded in observed software events and turns. Time in seconds and the interaction with the host's three-second acceptance limit remain physically unqualified.

The resend does not read or clear ASIC READY, read the proof again, change the proof bytes, restage the current work or issue RUN. A local failure before the first SEND succeeds uses the existing fault path. The retry shares the original finite TX-ready polling loop, which cannot preempt a blocked MMIO transaction. The existing sampled thermal-hold state still vetoes the resend. The added terminal branch stores a reason then invokes the original protection gate path and parks. On that branch the gate callback writes `0x10001` to `0x40000100` and `0x40000118`. The physical clock/reset domain of those words is unresolved.

## Terminal word and command handling

`0x4def0000 | (reason << 8) | generation` reports one of four reasons. The low byte is the committed generation, bounded to 1–240.

| Reason | State when the candidate stopped |
| ---: | --- |
| 1 | One resend succeeded locally and the second paced window expired without ACK. |
| 2 | The foreground ceiling arrived before the required Timer3 events. |
| 3 | The resend returned failure from the existing TX-ready budget. Part of the frame might already have been written. |
| 4 | The retained thermal hold vetoed resend. |

The stock-compatible CMD05 is one fixed eight-byte token. Wrong or reordered bytes are rejected. A duplicate exact token is ignored after return to idle and while the next generation is running. Once a later result reaches `ACK_PENDING`, that same exact token is indistinguishable from its own ACK. Host sequencing needs to prevent late copies. This profile adds no generation field to the wire protocol.

Work received while ACK_PENDING is still silently refused. An exact ACK consumes that pending result and publishes DONE, then next ARM. The frozen host exits after ACKing a complete old result while a replacement remains pending, and also has no recovery policy for a duplicate result while awaiting ARM. A physical run depends on paired host replay proving conservative behavior in those cases, with no ambiguous submission and a fresh attributed ARM before any replay of a previously rejected CMD00. No operator tar, private receipts or generated firmware are included.

## Reproduce from an authorized external workspace

Use Python 3.10 or newer, Capstone with RV32/RV32C support for replay, and the Windows Espressif `esp-14.2.0_20251107` RV32 toolchain used by the frozen builder. `expected.json` pins the relative paths and hashes of the external build inputs, the source replay model and every generated artifact.

```powershell
python -B experimental/g22-hour-v8-result-retry-v1/build_external.py --workspace $EvidenceWorkspace
python -B experimental/g22-hour-v8-result-retry-v1/test_external.py --workspace $EvidenceWorkspace
```

Each command builds twice in different temporary directories and checks the exact artifacts. Use `--output` with an absolute new directory outside the checkout to retain the generated files. The pinned application SHA-256 is `305758ea7180404e88b66f1c4238f460cc7777d55cdb6a53264634e66ab9be7b` and its CRC quartet is `2bbd4495 / 2ec733c1 / 5f3eb671 / fe5b9c7a`. The linked code ends at `0x199ac`, the runtime session ends at `0x4728`, and the reserved stack begins at `0x5000`. The extended endpoint has no separate physical fetch evidence.

The exact RV32I replay compares 344 ordered MMIO events and 202 UART bytes on the normal path with frozen hour-v8. It exercises first-send ACK, ACK on the retry boundary, successful second-send ACK, malformed first-wire capture, fixed-token ambiguity, failure of the first local send, all terminal reasons, and thermal veto. Long waits use seeded counters to drive the actual linked decision branches. The result is an instruction-order and state check with modeled peripheral I/O.
