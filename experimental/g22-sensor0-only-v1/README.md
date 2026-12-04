# G22 hour-v8 sensor0 callback only

This profile isolates the smaller of the two retained stock sensor routines. Sensor0 occupies 430 bytes from loaded `0x164c4` through its compressed return at `0x16670`. Sensor1 occupies 438 bytes from `0x16674` through `0x16828`. The model retargets only the hour-v8 Sensor0 call at `0x18418`, replacing `0x000780e7` with the linking JAL `0x694010ef`. It links the existing reconstructed `g1_sample_sensor0_bcd` and its support at `[0x1983c,0x1a570)` with entry `0x19aac`. Sensor1 and the original clock-gate helper remain in place. [Reconstructed calibration and arithmetic](../g22-bootstrap/src/calibration.c)

## Original acquisition and caller behavior

| Loaded sensor0 PC | Established operation |
| --- | --- |
| `0x164d4`, `0x164e0`, `0x164ec` | Write zero to ADC control `0x41200000` and `0x41200014`, then call the software delay with argument 100. |
| `0x16518`, `0x1651c`, `0x16530` | Read four aligned words from `0x41200010`, add their low ten bits, and call the delay with argument 50 after each sample. |
| `0x16554` through `0x16598` | Read the shared calibration word at `0x6fe0`, subtract it with 32-bit wrap, and apply the original unsigned conversion sequence. |
| `0x165a8`, `0x165b8`, `0x165c8` | Restore ADC control value 5, subtract ten times unsigned trim at `0x6fe8`, and add ten times unsigned trim at `0x6fe9`. Pack the final four decimal digits. |

The hour-v8 stage caller uses this BCD for CMD03 and work admission. Invalid packed BCD invokes the existing clock-gate callback and vetoes RUN. The invalid-BCD control injects a bad value after return to audit the retained caller; it is not an expected output of the arithmetic path. The separate Sensor1 protection caller and its overtemperature policy remain original. The acquisition routine contains no ADC-ready poll or software recovery for a blocked read. The replay checks interruption at all four ADC sample positions and leaves the same original prefix of operations.

## Reproduce offline

Use Python, Capstone 5.0.7, the existing Espressif RV32 toolchain and a local `qemu-riscv32` installation, in WSL on Windows. Provide the authorized external hour-v8 application with SHA-256 `1941ad3ff204b35d065d8fb2c1aba6135dd9185d5b675d60d8158a2c0327b972`. [Toolchain configuration](../g22-bootstrap/README.md)

```powershell
python -B experimental/g22-sensor0-only-v1/replay.py --baseline PATH_TO_HOUR_V8_APP
```

The exact stock-instruction replay compares ten ordered ADC and calibration accesses, including byte and word widths, all five software-delay arguments, packed BCD and caller state. It covers varying read values with high bits set, both ends of the startup-derived delta envelope, and trim arithmetic that wraps. The native RV32I QEMU check independently compares the reconstructed and reference source conversion over all 12,277 deltas from `-4088` through `8188`, passed using their uint32 representations. That envelope derives from four runtime samples in `[0,4092]` and a shared baseline in `[-4096,4088]` when both original startup calibrations finish normally. The exhaustive check compares source implementations. The exact original binary comparisons use the named representative acquisition fixtures.

Normal Sensor0 work admission, invalid BCD veto and the retained Sensor1 trip path match the stock fixture. The work-to-ACK replay matches 344 ordered MMIO events and 202 UART bytes. The replay reuses modeled sample values and original initialized RAM state. Physical acquisition time, ADC state and temperature scale remain unqualified. Equal delay arguments do not establish equal execution time. The two stock sensor trims and shared baseline remain dependencies on completed startup; the isolated callback does not replace them or calibrate the hardware.

Only source and tests are tracked. Both links are temporary, and the combined image exists only inside the instruction model. The profile has no transport or deployment outputs and does not change V9.
