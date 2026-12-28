# Components

One row per part. If two folders look like the same thing, the one listed here is the current one.

| Status | Meaning |
|---|---|
| **Stable** | In a release and run on a miner for hours |
| **Demonstrated** | Ran on a miner in limited tests. Still experimental |
| **Offline** | Built and tested without a miner |
| **In development** | Changing now, in an open pull request |
| **Superseded** | Replaced. Kept as history |
| **Not commissioned** | Must not be installed or run on a miner yet |

## On the controller board

| Component | Source | Status | Evidence and limits |
|---|---|---|---|
| Lua mining program | [`src/miner/custom-grin-miner.lua`](../src/miner/custom-grin-miner.lua) | Stable in 1.2.1 | 8.4 h run. Changes since the beta are Offline |
| Serial port choice and frame recovery | same file, [`custom-miner.init`](../src/openwrt/init/custom-miner.init) | Demonstrated | [1.2.2-beta.1](../releases/1.2.2-beta.1/release-notes.md). Port 0 only |
| **Native ARM mining program** | [`experimental/native-tuned-host`](../experimental/native-tuned-host/README.md), builds `r32` and `r39` | Demonstrated | [Native ARM results](https://github.com/holdengerr/iPollo-G1-Mini-Research/blob/main/docs/hardware/native-arm-delivery.md) |
| Hybrid Lua host for custom G22 firmware | [`experimental/continuous-host`](../experimental/continuous-host/README.md) | Superseded | [One hour, 37 accepted shares](https://github.com/holdengerr/iPollo-G1-Mini-Research/blob/main/docs/reverse-engineering/one-hour-asic-work-result.md), after the factory startup |
| ARM host for the custom G22 (R41) | [`experimental/custom-g22-r41`](../experimental/custom-g22-r41/README.md) | Offline, not commissioned | Never run on a miner |
| Pool connection | inside each mining program | as its program | |
| Proof checking | native host, and [`batch-verifier-v2`](../experimental/continuous-host/batch-verifier-v2) for bulk use | Demonstrated, Offline | |
| Stop, standby, start | [`src/standby`](../src/standby/README.md) | Demonstrated | 100 of 100 cycles, about 10 W |
| Regulator control | [`src/standby/pmbus.c`](../src/standby/pmbus.c) | Demonstrated | Core 1060 to 860 mV and back. No output was switched off |
| Guard | [`src/standby/g1ctl.c`](../src/standby/g1ctl.c) | Demonstrated once | Only the "ASIC runs with no miner" stop has fired. It cannot act if Linux hangs |
| Fan control | Lua program, [`custom-pwmctl.c`](../src/miner/native/custom-pwmctl.c), [`custom-fantach.c`](../src/miner/native/custom-fantach.c) | Stable | The shipped binaries were not built from this source |
| Fans to maximum on a lost sensor | [pull request 64](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/64) | In development | Needs a fault test on a miner |
| Stop when remote supervision is lost | not published yet | In development | [One physical test](https://github.com/holdengerr/iPollo-G1-Mini-Research/blob/main/docs/hardware/native-arm-delivery.md#later-sessions). Needs working Linux |
| Refuse to start on a wrong G22 image | [pull request 65](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/65) | In development | Needs a start test on a miner |
| Rail and controller telemetry | [`g1-railmon.c`](../src/miner/native/g1-railmon.c), [`custom-mcu-read.c`](../src/miner/native/custom-mcu-read.c) | Stable, optional | Some boards give no values |

## Web

| Component | Source | Status |
|---|---|---|
| Dashboard, metrics, login, admin | [`src/web`](../src/web), [`src/openwrt/cgi`](../src/openwrt/cgi) | Stable |
| Power API, `/cgi-bin/g1-power` | [`src/standby/package`](../src/standby/package), [reference](developer/power-api.md) | Demonstrated |
| New dashboard with login and Prometheus output | [`mining-web`](../experimental/custom-g22-r41/outputs/mining-arm-link-v1/mining-web) | Offline, not commissioned. Needs the native mining service |

## On the G22

| Component | Source | Status |
|---|---|---|
| Firmware in releases | Factory image with changed clock and voltage settings, made by [`v028-g1m-generate-firmware.lua`](../src/openwrt/bin/v028-g1m-generate-firmware.lua) or the [firmware studio](../tools/mcu-firmware-studio/README-mcu-firmware-studio.md) | Stable. The factory image is not in this repository |
| Loader program on Linux | [`custom-mcu-loader.c`](../src/miner/native/custom-mcu-loader.c) | Stable in 1.2.1. Later diagnostics are Offline |
| **Custom firmware (R40)**: startup, ASIC setup, work, results, watchdog | [`experimental/custom-g22-r41`](../experimental/custom-g22-r41/README.md) | Offline, not commissioned |
| Earlier custom firmware and single-change tests | [`experimental`](../experimental/README.md) | Mostly superseded |

The corrected watchdog, which measures elapsed time and resets a stuck engine sooner, is part of R40. No miner has run it.

## Tools

| Component | Source | Status |
|---|---|---|
| Tuning engine and session importer | [`tools/autotune`](../tools/autotune/README.md) | Offline |
| Run scoring and audits | [`tools/measurement`](../tools/measurement/SOURCE_AND_METRIC_NOTES.md) | Offline |
| Build entry point | [`tools/build.sh`](../tools/build.sh) | [Guide](developer/building.md) |
| Rebuild of older revisions | [`tools/recovery`](../tools/recovery/README.md) | Offline |
| Release image builders | [`build-release-image.sh`](../scripts/build-release-image.sh), [`build-1.2.2-beta.1.py`](../scripts/build-1.2.2-beta.1.py) | Need files that are not in this repository |

## Not published

| Item | Reason |
|---|---|
| Factory SD image, root filesystem and G22 firmware | Vendor property. [Supply your own](developer/building.md#factory-files) |
| Helper binaries taken over from earlier images | Origin or matching source not established |
| Raw session records and recovery archives | Contain pool logins and network details |
| Older G22 patch injectors and an offline device adapter | Built around vendor code, or kept isolated until reviewed |
