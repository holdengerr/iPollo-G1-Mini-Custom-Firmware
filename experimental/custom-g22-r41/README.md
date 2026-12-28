# Custom G22 firmware (R40) and matching ARM host (R41)

**Status: built and tested offline. Not commissioned. Do not install either output on a miner.**

This is the newest project-owned firmware for the G22's RISC-V controller, together with the ARM Linux host that talks to it. It contains no vendor code. The build produces review files only, marks them `deployable: false`, and gives them a `.review` suffix.

Three things must exist before this pair may run on hardware:

1. an independent timing source, so that a stalled controller can be recognised (`independent_sample` returns false today)
2. bootstrap and temperature providers that work without the factory startup
3. a supervised stop and recovery path for the new bus owner

The native ARM host that *has* mined on hardware is a different build: [`experimental/native-tuned-host`](../native-tuned-host/README.md). It used the installed tuned controller firmware, not this one.

## What is where

The paths below `outputs/` are the original build layout. The build scripts depend on them, so they are kept.

| Path | Contents |
|---|---|
| `outputs/mining-arm-link-v1/campaign-g22-app-v1/mcu`, `protocol` | controller runtime, work staging, result export, sensing, handoff, link protocol |
| `outputs/mining-arm-link-v1/mining-g22` | reviewed changes applied on top: result priority, graph count at launch, elapsed-time watchdog and recovery |
| `outputs/mining-arm-link-v1/mining-link` | ARM mining engine, receipts, board access and accounting |
| `outputs/mining-arm-link-v1/campaign-gate-window-v1/host` | pool client, scheduler, proof ledger, reader and writer |
| `outputs/mining-arm-link-v1/standby-v1` | startup, bus ownership, cooling, regulator reading and stop control |
| `outputs/mining-arm-link-v1/mining-power` | native miner integration with the standby service |
| `outputs/mining-arm-link-v1/mining-web` | authenticated dashboard, CGI and Prometheus output |
| `outputs/parallel-engineering/asic-engine/g22_first_staged_v1` | project-owned controller loader, previously not in any repository |
| `g1m-custom-firmware/` | shared bootstrap source and proof mathematics, pinned to the revision this build used |

## Rebuild

Needs Python 3.13 or later, GNU patch, coreutils, `sh`, and two compilers:

- Espressif `riscv32-esp-elf` esp-14.2.0_20251107 (GCC 14.2.0)
- Arm GNU Toolchain 15.2.Rel1, x86-64 Linux host, `arm-none-linux-gnueabihf`

The first step runs on Windows or Linux. The second needs Linux or WSL. Output folders must be new and outside this folder. Keep LF line endings.

```sh
sha256sum --quiet -c SHA256SUMS
export G1_RISCV_TOOL_BIN=/path/to/riscv32-esp-elf/bin
python3 -B rebuild.py g22 /tmp/g22-review
export CC=/path/to/arm-none-linux-gnueabihf-gcc
python3 -B rebuild.py arm /tmp/arm-review /tmp/g22-review
```

The script stops if any output differs from these SHA-256 values:

| Output | SHA-256 |
|---|---|
| controller ELF (R40) | `50badcf623584a11ba2c7d0b8cc38a817293e54b965a4773f2af9ba844f6c97d` |
| controller application and loader pair (R40) | `9ab81f91c660e4c86ca27e9ea8cd91dc6b5bdde7229eb7becd3a4ce9bcecb0bc` |
| ARM host (R41) | `551ff2f8d993b0b44e26d75e6556c1e1e8b4a709597379f5024dfd59a7b0738d` |

The dashboard overlay it also writes is incomplete on its own and must not be installed.

## Origin

Assembled from the project's engineering branch `mining/arm-link-v1` (R40 `1737781`, R41 `b06c74f`). The dashboard font is Public Sans under the SIL Open Font License 1.1. Its notice is in `mining-web/OFL.txt` and must stay with `font.css`.
