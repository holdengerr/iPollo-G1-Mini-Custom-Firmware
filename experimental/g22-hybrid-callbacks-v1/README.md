# Hour-v8 hybrid with source-owned sensor and clock callbacks

This offline profile preserves the original hour-v8 application's stock startup, A4 hook and work/result code, then changes three transfer instructions to call project-built replacements for the two runtime ADC sensors and the clock-gate helper. It adds no initialized data or new regulator, clock-scalar, work, or thermal policy changes.

| Loaded PC | Original destination | Source callback |
|---|---|---|
| `0x17ed4` | `0x16070` | `g1_set_clock_control_words` |
| `0x18384` | `0x16674` | `g1_sample_sensor1_bcd` |
| `0x18418` | `0x164c4` | `g1_sample_sensor0_bcd` |

The compiled functions occupy `[0x1983c,0x1a5c8)`. All pre-existing app bytes outside these three instruction words are preserved. The loader remains the verified original Mini image. The project sources are shared with the held [source-only G22 profiles](../g22-source-staged/README.md), with calibration and software floating-point from [the bootstrap reconstruction](../g22-bootstrap/README.md). This hybrid profile still relies on stock-initialized ADC baseline and trim state.

## Reproduce with separately supplied inputs

The profile does not include the stock-prefix hour application or original loader. Use authorized local copies matching these SHA-256 values.

| Build input | SHA-256 |
|---|---|
| Frozen hybrid hour-v8 app image | `1941ad3ff204b35d065d8fb2c1aba6135dd9185d5b675d60d8158a2c0327b972` |
| Verified original stock Mini loader | `edfd117fc98657d869a1ef9c44c7657d7677cbc1baa6ec41653179c835a55ab1` |

Run the offline builder from the repository root with Python, the existing bootstrap RV32 toolchain (or `G1_RISCV_TOOL_BIN`) and Python Capstone 5.0.7.

    python -B experimental/g22-hybrid-callbacks-v1/build.py --baseline INPUT_APP_BIN --stock-loader INPUT_LOADER_BIN

The default builds in temporary storage. Use `--output` with a new directory outside the checkout to retain a copy of the verified payload, sidecar, callback ELF, linker map, disassembly and replay receipts. The builder verifies both input hashes before using them and checks the held artifact pins in `expected.json`.

The exact-binary replay compares ordered I/O, packed sensor BCD, caller state, and gate-control writes under identical modeled samples. It covers valid and invalid BCD and both thermal boundaries. It checks SP before and after every modeled instruction against `[0x5000,0x6dc0]` and rejects a synthetic transient underflow that would have restored SP before returning. Writes of `0x10001` to `0x40000100` and `0x40000118` establish the modeled gate-control transition. Their physical clock-stop effect remains unresolved. The work-to-ACK fixture matched 344 ordered I/O events, 202 UART bytes, the 44-word snapshot, wrong ACK rejection, and exact ACK followed by DONE and ARM. The ASIC result payload is synthetic. The evidence establishes modeled equivalence of these paths. The appended fetch range, physical timing, deployed callbacks and cold boot are unqualified.

The callback C sources include project reconstructions of vendor firmware behavior. This profile packages no vendor firmware, raw run receipts, or deployment automation. See the bootstrap provenance note for derivative-source context.
