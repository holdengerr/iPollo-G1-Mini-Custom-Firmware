# Source-only G22 bootstrap and loader prototype

This directory builds a new loader at MCU `0x1000` and applications at `0x10000` from the included source files. The builder reads **no original application or loader binary**. It retains source reconstructions of the Mini ASIC initializer, regulator bit-bang interface, soft-float sensor conversion and work/result engine, with changes documented below. These are project research sources derived from original firmware behavior; the build is independent of a vendor binary prefix but is **not** a qualified replacement for the production boot process.

## Outputs

From this directory, run `python build.py` and `python tests/run.py`. The build requires the pinned RV32I compiler/binutils and QEMU through WSL as described by the scripts. No original firmware image is an input.

| Build | Behavior | SHA-256 |
| --- | --- | --- |
| `build/source-loader-unqualified.bin` | Self-built controller setup, CRC publication and jump to app. Host download and first-executable selection unqualified. | `e1fae96180126a4898e9714fba75ad3d840022402c7e3de8267df6a53d3fc3c6` |
| `build/source-app-bootstrap-held.bin` | Own UART/timer, bounded regulator setup, clock scalars and ADC calibration; publishes held marker `0x4643ee01` and parks before ASIC reset/work. | `70e6937bf2a7d4ec5aff626e23d0dc9333de2d50d2b71cec1d5bf80e352386e2` |
| `build/source-app-work-unqualified.bin` | Same bootstrap followed by source-built ASIC reset/bank/mode and two serialized work generations with source-built ADC sensor conversion and thermal guard. **Not a live candidate.** | `e1a6783b1c71a12d93b0d374ceb0a9f97901cce9cccd851a89cabc76003ceef3` |

The application code ends at `0x113cc` and `0x14338`; the loader ends at `0x11c0`. The proposed sidecar layouts under `build/` have zero-length initialized data regions. Their acceptance by the host download protocol has **not** been established. ELF, disassembly, maps, metadata and hashes are under `build/`.

The source loader computes the loader-data CRC from `0x1f000`, matching the staged data address. An earlier source revision used `0x1e000`; its zero-length data profile masked the wrong base. The correction changes the loader code image and its hash, while the present zero-word data CRC stays `0xffffffff`. A separate nonzero-data exact-instruction fixture verifies the corrected base; it does not qualify physical boot selection.

## Bootstrap sequence and limits

The source reproduces the stock sequence at the level of observable transactions, with bounded failure instead of stock's potentially unlimited outer regulator retry. It initializes the host UART and Timer0, probes board byte `0xa0/04`, selects board-dependent setpoints, probes the C0/B4/fallback regulator families, writes and checks the original limit words, writes the tuned regulator commands, samples the `0xa0/05` clock override, programs two clock triplets, reads back both scalars, calibrates the two ADC apertures, and reads trim bytes. It stores baseline and trims in the original RAM locations before any ASIC call. The work profile then calls `g1_reset_asic_gates()`, `g1_init_asic_banks()` and `g1_configure_asic_mode(1)`, and enters the dynamic work/result runtime.

Timer0 setup now assigns `mie=0x80` before enabling global interrupts. The prior set-bits instruction could retain unrelated interrupt enables inherited from an earlier execution stage. A focused RV32I model with an injected stale bit preserved the exact A4 reply under the assignment form and trapped under the old form. This is an offline control-flow result; the physical interrupt state and source-loader entry remain unqualified.

The source image does **not** establish that a regulator command value is a measured physical voltage. The final rail target writes have no independently qualified readback; `final_rail_write_readback_qualified` remains false. The `0xaf` primary scalar and derived secondary scalar reproduce the local 2100-MHz application logic, with the original `0x87` fallback after the board override response. Neither scalar proves its physical clock-domain ownership. The two ADC readings are four-digit packed BCD values; units and sensor placement remain unresolved. The thermal runtime mirrors the original sensor-1 `0x1951/0x1650` hysteresis and high-temperature clock-control call, whose electrical effect remains unverified. The work build is explicitly labeled `allow_unqualified_rails=true` to prevent accidental promotion.

## Offline validation

RV32I QEMU tests exercise C0, B4 and fallback regulator branches; high/low board setpoint selection; clock override and readback failure; ADC baseline and trim validation; regulator failure; and exact source-built sensor conversion against the pinned earlier reconstruction for every ADC delta from 0 through 4092. The linker rejects unexpected initialized/uninitialized data or literal pools in the application code region. This matters because earlier physical smoke tests did not establish data loads from executable memory. The runtime source is the same dynamic serialized work engine as the hybrid v2 branch, but no full target MMIO execution is modeled by these tests.

## Provenance and release boundary

`src/asic.c`, `runtime.c`, `regulator_bus.c`, `calibration.c`, `app_softfloat.c`, related headers, and the work engine began as copies of the project's reconstructions. Local changes remove the engine's code-region address table, construct soft-float constants in registers, and replace retained-stock sensor calls with linked source functions. All inputs are included here; toolchain and QEMU are external build tools. The source package contains no machine credentials or original firmware image. Review derivative-source licensing before public redistribution. [Source hashes](SOURCE_SHA256SUMS) record the exact included files.

## Physical qualification gate

The current host-controlled loading sequence has shown resident stock startup before custom image transfer. These source-built bytes alone do not make the custom loader or app the first executable. The missing physical evidence is a **demonstrated reset/download/boot selection path** that holds the resident application from executing while the custom loader and app are staged and verified, then releases directly to the custom loader, with synchronized observation capable of excluding earlier stock regulator and ASIC accesses. A unique first marker or absence of a stock UART banner alone is insufficient. Until this path and independent original-image recovery are demonstrated, neither image may be treated as a full-custom or unattended miner. [Recovery and gate](RECOVERY_AND_BOOT_GATE.md)
