# G22 hour-v9 continuation after ACK

This source profile adds a bounded result-collection mode to the hybrid hour-v8 MCU application. The first three exact CMD05 responses return to READY polling on the same staged work. The fourth response retires that work locally. The ACK path leaves RUN and the existing guard counters alone. A subsequent watchdog rescue can still restrobe RUN under the hour-v8 rules. The profile has only been tested offline.

## Paired host behavior

- Initial capability is `0x4dca0100` at the established result slot. After the first three ACKs the continuation value is `0x4dca0000 | (generation << 8) | ordinal`. The latter is advisory because the next proof, a rescue, a replacement or a fault may supersede it.
- A new work generation is committed only by a CRC-valid CMD01 with status `a1 a1`, preceded by the existing CMD03. A CRC-valid CMD00 received while a proof ACK is pending produces `b2 b2`, preserving the prior generation. The corresponding old CMD04 is already queued before the busy response.
- The expected ACK remains `ff 55 05 00 a5 a5 bb 81`. It carries no proof identity. The paired host serializes complete writes and acknowledges each complete CRC-valid CMD04 once. Math and pool eligibility checks remain the host's responsibility, including independent matching against retained exact work and suppressing duplicate proofs across generations.
- The MCU compares the nonce and 42 edges against previously emitted results within the active generation. Telemetry and CRC changes alone do not create a new result. Eight cumulative duplicates fault the application. A new admitted generation clears this comparison history.

After the fourth positive ACK the existing DONE and next ARM semantics apply. The existing generation-240 terminal suppresses ARM241. The held candidate requires a host that understands continuation and busy handling. Independent proof attribution, physical timing and the extended instruction-fetch span remain hardware questions.

## Reproduce with external inputs

Use Python 3.10 or newer, the Espressif 14.2.0 RV32 toolchain used for the held image, native GCC or GCC in WSL, and `qemu-riscv32` in WSL. Supply the authorized evidence workspace. [Input and artifact pins](expected.json)

```powershell
python -B experimental/g22-hour-v9-continuation-v1/build.py --workspace PATH_TO_EVIDENCE_WORKSPACE
```

With `--baseline PATH_TO_HOUR_V8`, the five hour-v8 sources and `package/a4-async-timer3-hour-v8-bounded240.bin` may reside in a separate directory. The verified stock loader and support sources resolve against `--workspace`. `--rv-tools` selects a separate toolchain directory. Each external source and image is hash-checked before it is used. The builder copies those bytes into scratch storage and does not execute code from the evidence archive. It builds twice, compares both outputs and verifies the held flat image, ELF, disassembly, sidecar, and first-work model trace against the pinned artifact hashes.

The default run keeps build artifacts in temporary storage. To retain verified artifacts, pass `--output PATH_TO_NEW_DIRECTORY` outside the checkout. The repository carries the transformation, assertions, inputs and artifact hashes. The external reconstruction support sources include project analyses of original firmware behavior. The resulting hybrid image retains the original startup prefix and uses the verified original loader. [Bootstrap provenance](../g22-bootstrap/README.md)

The native differential checks 315 ordered ASIC/UART transactions through the first ACK against frozen hour-v8. Native and RV32I mock replays cover the four-proof bound, exact ACK and its 64 single-bit mutations, replacement and busy handling, failed BUSY transmission, duplicate handling, continued timer service, watchdog restrobe and thermal fault. The raw application SHA-256 is `ccf0b2f071a3bed4209873fe958fa1896a9c051c4dd133a9f4f2b854982818dd`. Its application, application-data, loader and loader-data CRCs are `ae424c0f/2ec733c1/5f3eb671/fe5b9c7a`.
