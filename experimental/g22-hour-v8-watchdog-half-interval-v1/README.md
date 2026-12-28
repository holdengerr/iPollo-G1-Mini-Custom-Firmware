# Hour-v8 watchdog half interval

An offline source profile for testing whether earlier progress sampling improves proof yield. The builder applies one source change to frozen hour-v8 in temporary storage and requires a byte-for-byte match with the reviewed image. This profile contains source and hashes. Reproduction requires authorized external inputs, including the original loader and hour-v8 evidence. The generated application still uses the stock early startup path.

The builder changes `PROGRESS_SAMPLE_INTERVAL` from `0x20000` to `0x10000` in `async_runtime.c`. The resulting flat image differs from hour-v8 by one byte, at offset `0x151fa` (loaded at `0x181fa`). The aligned instruction at PC `0x181f8` changes from `00020737` (`lui a4,0x20`) to `00010737` (`lui a4,0x10`). Application boundaries and the loader sidecar match frozen hour-v8.

The established progress observation remains a 32-bit load at `0x41000030` after the READY-low threshold. READY-high still takes precedence. Six equal samples are still needed to rescue a generation, and the three-rescue cap and thermal veto still apply. The same helper and operations run when the earlier sample reaches the rescue decision. Sampling at a different point can change whether or when the decision is reached.

The earliest six-flat rescue requires 393,216 READY-low turns, compared with 786,432 in frozen hour-v8. The foreground-loop spin uses 1,024 iterations with two instructions per iteration. Allowing the first eligible poll in the work launch turn, the intervening spin alone accounts for at least 805,304,320 instructions for the candidate and 1,610,610,688 for the original. The archive establishes no physical time conversion for those turns. The smaller count can restage a useful generation earlier, including during a temporary flat period. This profile provides no measured yield gain or physical validation.

## Reproduce and replay

Use Windows with Python 3.10 or newer, Capstone with RV32/RV32C support for replay, and the Espressif RV32 toolchain used by the frozen builder (`esp-14.2.0_20251107`). The authorized evidence workspace must contain the project files named in `expected.json` at their listed relative paths.

```powershell
python -B experimental/g22-hour-v8-watchdog-half-interval-v1/build_external.py --workspace C:\G1MiniReverse
python -B experimental/g22-hour-v8-watchdog-half-interval-v1/test_external.py --workspace C:\G1MiniReverse
```

Both commands rebuild twice in different temporary directories. The builder verifies external input hashes, the exact image delta, the unchanged sidecar, a full CRC quartet of `4a7926ae / 2ec733c1 / 5f3eb671 / fe5b9c7a`, and every generated artifact hash. The pinned output application SHA-256 is `3ec40a01cbe8df575aed3a2e286db2f95b2ea574992d11a6aef5379307d637a5`. Use `--output ABSOLUTE_NEW_DIRECTORY_OUTSIDE_CHECKOUT` on the builder to keep verified output locally.

The replay runs the actual original and candidate instructions against the same fixtures. It seeds the loop counter just below each threshold to test the exact decision boundaries. It compares the 35-event rescue transaction trace after both versions qualify for rescue, and the ordinary work lifecycle's 344 MMIO events and 202 UART bytes. The cases cover READY precedence, a changed progress sample, replacement clearing history, Sensor1 veto, thermal hold and the rescue cap. The model exercises instruction ordering and state changes. Actual timing and hardware state remain unmeasured.
