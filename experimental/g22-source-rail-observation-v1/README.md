# Source C0 PAGE1 rail observation — offline experiment

**Status: reviewed offline candidate; physical dispatch HOLD.** This package builds from the tracked [`g22-bootstrap`](../g22-bootstrap/README.md) source and linker using relative paths. It has its own `boot_main.c` and `rail_probe.c/.h`; it does not contain a copy of the bootstrap source tree, an original firmware image, a loader, a device address, or a deployment script. The generated `package/` is ignored by Git.

## Behavior and reporting

The application starts at `0x10000`, initializes the primary UART and timer, and executes the **full source bootstrap**. That sequence writes regulator settings, programs both clock scalar triplets, reads scalar registers, calibrates both ADCs, and stores baseline and trim values. This experiment is therefore **not a passive read-only probe**. It does not link or call the ASIC initializer, issue ASIC RUN, or start work.

The C0 branch selects PAGE 1 before its final regulator write to `0x21`: `0x0424` for the normal source path or `0x03d4` for the low-board path. Clock and ADC operations follow without another regulator PAGE command. After successful bootstrap, this candidate performs exactly one `regulator_read(0xc0, 0x8b, raw, 2)` on that selected page and publishes the two bytes, little-endian. It does not add a PAGE write, retry that read, or read back `0x21`. The B4 and fallback branches publish unsupported without a `0x8b` read.

| Host-readable word at `0x4f000208` | Candidate meaning |
| --- | --- |
| `0x46430001`, `0x46430002` | Entry, then source bootstrap complete. |
| `0x6a910001` | C0 selected; about to issue the new read. |
| `0x6ac0hhhh` | Raw returned 16-bit word; `0x6ac00000` is a valid zero. |
| `0x6aff0002` | C0 read returned failure. |
| `0x6aff0003` | B4 or fallback; no telemetry read. |
| `0x6aff0004` | Probe callback unavailable. |
| `0x4643f000 | result` | Source bootstrap failed before the probe. |

The reporting location normally carries the loader-code CRC. A retained pre-read marker could mean a blocked read, interrupted execution, failed publication, or an intermediate host sample. A visible result does not establish retirement of the final store. It must be attributed to the exact image, transfer and readback record. The code reports a **raw regulator-controller value**, not an independently measured ASIC die voltage or DDR voltage. The firmware's PAGE labels and the physical rail mapping remain separate questions. The ISL68127 documentation defines `0x21` as VOUT_COMMAND and `0x8b` as READ_VOUT, but a constant match does not independently identify the populated device or prove page persistence on this assembly. [Renesas ISL68127 datasheet](https://www.renesas.com/en/document/dst/isl68127-datasheet).

## Offline build and checks

Run `python -B test.py` in this directory. The test compiles an RV32I fake-bus program with the tracked bootstrap source, runs it under QEMU, then builds the application twice and compares the packed images. It checks the exact 13-transaction C0 regulator sequence, including PAGE 1 and the final target write before the one added read; the 20 clock/ADC MMIO operations; normal and low-board targets; nonzero, zero and failed reads; and B4/fallback skips. It also checks the linked symbol inventory and pins the reviewed packed image SHA-256.

The pinned RV32I toolchain is found at the path in `build.py`, or through `G1_RISCV_TOOL_BIN`. On Windows the fake-bus test uses `qemu-riscv32` through WSL. These tests model transactions; they do not establish physical bus ownership, timing, readback, or rail voltage.

The reviewed packed image is 58,484 bytes with SHA-256 `57cc5c47cee30dbdb70e4cfdba8efd76a26ac58baf0b7d76dee48f55d8aeb950`, app-code CRC `0x36363ac1`, and app-data CRC `0x8498c803`. `package/metadata.json` and `package/SHA256SUMS` describe generated artifacts. The output contains only the application and its sidecar, not a loader. The original bootstrap source and linker remain tracked in `../g22-bootstrap/` and are consumed directly.

## Physical HOLD

The source bootstrap's rail, clock and ADC writes, custom-image handoff state, recovery, and bounded host readback attribution require separate physical qualification. The known host-controlled loading sequence has allowed resident stock startup before custom transfer. This package does not prove the source application is the first executable or that the regulator starts from a known page or power state. It is not a candidate for unattended deployment, voltage tuning, or profitability claims. Physical testing must use one qualified hardware operator and a separately reviewed run plan with control-loss and thermal stops.
