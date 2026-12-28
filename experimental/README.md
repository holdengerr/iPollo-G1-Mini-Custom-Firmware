# Experiments

Nothing here is part of a release, and nothing here installs itself. The two folders to start with:

| Folder | What it is | Status |
|---|---|---|
| [native-tuned-host](native-tuned-host/README.md) | Native ARM mining program for the G22 firmware already on the miner | Mined on hardware in short runs |
| [custom-g22-r41](custom-g22-r41/README.md) | Project-owned G22 firmware and its ARM host | Built and tested offline. **Do not install** |

## Libraries and tools

All tested offline only, unless noted.

| Folder | Purpose |
|---|---|
| [host-scheduler](host-scheduler/README.md) | Job replacement and result handling as a library |
| [tagged-proof-link](tagged-proof-link/README.md) | Result queue in which each acknowledgment names its result |
| [compact-lifecycle](compact-lifecycle/README.md), [g22-lifecycle](g22-lifecycle/README.md), [queue-window-v1](queue-window-v1/README.md) | Follow results through a queue |
| [epoch-supervisor-offline-v1](epoch-supervisor-offline-v1/README.md) | Rules for moving between mining sessions |
| [bank-wait-v1](bank-wait-v1/README.md) | Counter rollover in short waits |
| `diagnostic-collector` | Fan and controller diagnostics for the SD cooling environment |
| `sd-boot` | Checks the SD card layout. Used on one [attended SD boot](https://github.com/holdengerr/iPollo-G1-Mini-Research/blob/main/docs/hardware/attended-sd-boot.md) |
| `tach-rate` | Fan speed from edge counts, with expiry |
| [fixtures](fixtures/README.md) | Frozen source that older tests compare against |

## The road to custom G22 firmware

Kept so that published results can be traced. The current version is `custom-g22-r41`.

| Folder | Question | Outcome |
|---|---|---|
| [continuous-host](continuous-host/README.md) | Can a Lua host mine with custom G22 code? | **Yes, on hardware.** [One hour, 37 accepted shares](https://github.com/holdengerr/iPollo-G1-Mini-Research/blob/main/docs/reverse-engineering/one-hour-asic-work-result.md), after the factory startup. Its `-v1` subfolders are single offline changes |
| [g22-bootstrap](g22-bootstrap/README.md) | Can startup and ASIC setup be built from source? | Builds. Base for R41 |
| [g22-source-staged](g22-source-staged/README.md), [g22-source-timer-a4-app-v1](g22-source-timer-a4-app-v1/README.md) | Smaller steps toward a source-only start | Offline |
| [g22-hour-v8-clock-reassert-v1](g22-hour-v8-clock-reassert-v1/README.md), [half interval](g22-hour-v8-watchdog-half-interval-v1/README.md) | Do clock or watchdog changes help the hour build? | [Clock](https://github.com/holdengerr/iPollo-G1-Mini-Research/blob/main/docs/reverse-engineering/clock-control-reassertion-screen.md) and [watchdog](https://github.com/holdengerr/iPollo-G1-Mini-Research/blob/main/docs/reverse-engineering/watchdog-half-interval-timeout.md) notes |
| [g22-hour-v9-continuation-v1](g22-hour-v9-continuation-v1/README.md) | Keep searching after a result? | [Works, no clear gain](https://github.com/holdengerr/iPollo-G1-Mini-Research/blob/main/docs/reverse-engineering/continuation-after-ack-screen.md) |
| [result retry](g22-hour-v8-result-retry-v1/README.md), [replacement](g22-hour-v8-proof-preserving-replacement-v2/README.md), [ready recheck](g22-hour-v8-ready-recheck-v3/README.md), [ACK marker](g22-longrun-ack-marker-v1/README.md), [parser recovery](g22-parser-recovery-v2/README.md) | Avoid losing results | Offline. The ideas are in R41 or replaced by it |
| [sensor 0](g22-sensor0-only-v1/README.md), [sensor 1](g22-sensor1-only-v1/README.md), [clock gate](g22-clock-gate-only-v1/README.md), [all callbacks](g22-hybrid-callbacks-v1/README.md), [Timer0 owner](g22-bootstrap-timer0-owner-v1/README.md), [rail observation](g22-source-rail-observation-v1/README.md) | Replace one factory routine at a time | Offline |
| [loader-fd-custody-v1](loader-fd-custody-v1/README.md), [four-file snapshot](loader-four-snapshot-offline-v1/README.md), [file-size cap](limit-file-cap-offline-v1/README.md), [matched loader setup](g22-matched-loader-setup-v1/README.md) | Make loading safer to check | Offline |
