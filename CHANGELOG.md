# Changelog

Versions follow the [release process](docs/developer/release-process.md#versions).

## Security

1.2.0, 1.2.1 and 1.2.2-beta.1 have security problems that can give others full control of the miner. Read the [security notice](SECURITY.md).

1.2.0 also comes with a mining pool account that is not yours. [Check where your rewards go](SECURITY.md#check-pool).

## Unreleased

In `main` and in no release. **Tested offline only** unless noted.

- Standby, regulator control, guard and power API in `src/standby`. Tested on one miner. Not part of the image.
- The dashboard shows where each voltage value came from and drops old readings.
- Support bundles can include fan input diagnostics.
- Shell helpers no longer inherit the mining serial port.
- Repeated results are matched to the right submission.
- Statistics are encoded once per update.
- The loader reports unreadable GPIO samples as unknown.
- The image builder no longer adds an SSH key.
- One build command, one test command and automatic checks.

## 1.2.2-beta.1 (2026-12-12, pre-release)

- Chooses the mining serial port from the controller that was loaded, instead of always using one port.
- Recovers status messages from damaged results and handles several messages in one read.
- Tested in two 20-minute runs on one miner. Only one of the three ports was tested on hardware, and flashing the image was not tested.

[Full notes](releases/1.2.2-beta.1/release-notes.md)

## 1.2.1 (2026-08-17)

- The trend graph no longer shows restarts as drops to zero.
- New controller loader that tries each supported bus and checks the loaded firmware.
- The mining program restarts itself after an unexpected exit.
- Controller and voltage reads no longer collide.
- Larger support bundles with pool names hidden.
- Tested for 8.4 hours at 2100 MHz.

[Full notes](releases/1.2.1/release-notes.md)

## 1.2.0 (2026-07-04)

First public release candidate of the standalone custom firmware repository.

Highlights:

- custom dashboard, metrics page, and admin UI
- cookie-based login page with default `admin` / `admin` (see [Security](#security))
- DHCP default network mode for first boot on unknown LANs
- bundled safe, balanced, and experimental profiles
- on-device MCU firmware generation and apply flow
- firmware upload + manifest apply flow
- PMBus input power integration
- optional debug UART readback integration for live Vddr/Vcore/reset count
- support bundle generation
- 48-hour miner history buffer for charting
