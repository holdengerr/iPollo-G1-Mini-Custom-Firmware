# G22 hour-v8 Sensor1 protection callback only

This source-only profile retargets just the frozen hour-v8 Sensor1 call at loaded PC `0x18384`, replacing `0x000780e7` with linking JAL `0x728010ef`. The original destination is `0x16674`. The existing reconstruction links at `[0x1983c,0x1a574)` with Sensor1 entry `0x19aac`. The 3,384-byte linked section has SHA-256 `cd0b4292b63981c67918a89efdb3d0678df1f31e93f9c89fae7665d903de7f3f`. Only the in-memory replay retargets the call. Sensor0 at `0x164c4`, the stock gate at `0x16070` and the hour-v8 protection logic retain their instructions. [Reconstructed acquisition and conversion](../g22-bootstrap/src/calibration.c)

## Stock Sensor1 acquisition

| Loaded PC | Operation |
| --- | --- |
| `0x16688`, `0x16694`, `0x166a0` | Zero control words at `0x41200020` and `0x41200034`, then invoke the software delay with argument 100. |
| `0x166cc`, `0x166d0`, `0x166e4` | Read four words from `0x41200030`. Accumulate each low ten-bit sample and invoke the software delay with argument 50 after each. |
| `0x16708` to `0x1674c` | Read shared baseline at `0x6fe0`, subtract with uint32 wrap, then run the original unsigned-to-packed-display conversion chain. |
| `0x16760`, `0x16770`, `0x16780` | Restore control value 5. Subtract ten times the byte at `0x6fea` and add ten times the byte at `0x6feb` before the final four-digit BCD packing. |

The stock routine polls no ADC-ready flag and carries no software fallback for a nonreturning sample load. The original and reconstructed instruction paths agree on all ten ordered ADC and calibration accesses and their widths, all five delay arguments, the returned BCD in the selected masked/variable/wrap cases, and preserved caller registers. While the linked source conversion matches the reference source on 12,277 startup-derived deltas, neither the selected exact binary cases nor the arithmetic replay measures sample spacing or the physical conversion scale.

## Protection replay

The retained hour-v8 caller begins at `0x18334`. It samples on the first call and when its incremented counter reaches 65,536, and otherwise returns according to the stored hold bit with no ADC transaction. The code beginning at `0x18388` rejects any nondecimal nibble. It sets hold and calls the unchanged gate helper for malformed BCD or a value at or above `0x1951`. It clears a previous hold only below `0x1650`. These are packed values without assigned temperature units. The digit check and this scheduling belong to the hour-v8 caller.

| Initial state and replay value | Observed modeled decision |
| --- | --- |
| Clear, normal `0x1472` | Proceed; no gate call. |
| Clear, `0x1950` | Proceed; no gate call. |
| Clear, exact `0x1951` or high `0x2176` | Set hold, call original gate, reject work. |
| Clear, invalid `0x15fa` | Set hold, call original gate, reject work. This case injects the bad word after acquisition. |
| Held, `0x1651` or exact `0x1650` | Keep hold; no new gate call. |
| Held, `0x1649` | Clear hold and proceed. |
| No sampling due, held or clear | Return stored policy without ADC or gate access. |

The high and threshold values in the table are produced by the original and reconstructed callbacks from selected ADC inputs. The invalid case preserves the original decision path and does not imply the acquisition normally emits invalid digits. Interrupting any one of the four sample reads, both with and without a previous hold, leaves the same partial access prefix. The caller never reaches its protection decision or gate call in those fixtures. An actual stalled bus still requires the external recovery path. Normal work-to-ACK replay matches 344 ordered MMIO events and 202 UART bytes.

## Offline replay

Use the existing Espressif RV32 compiler, Python, Capstone 5.0.7 and local `qemu-riscv32`, in WSL on Windows. Supply an authorized external frozen hour-v8 app with SHA-256 `1941ad3ff204b35d065d8fb2c1aba6135dd9185d5b675d60d8158a2c0327b972`.

```powershell
python -B experimental/g22-sensor1-only-v1/replay.py --baseline PATH_TO_HOUR_V8_APP
```

The profile reuses the tracked callback linker and Sensor0 reference-conversion fixture, compiles twice in temporary storage and checks the exact linked bytes before testing. The stock-initialized baseline and trim bytes, physical acquisition timing, effects of the gate stores, earliest boot dependencies and physical fetch remain open. There is no firmware package, sidecar, transfer code or live dispatch. [Replay](replay.py) · [Toolchain and earlier calibration model](../g22-bootstrap/README.md)
