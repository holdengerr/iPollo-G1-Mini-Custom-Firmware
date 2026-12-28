# G1 Mini custom firmware

> [!CAUTION]
> **Security problem in 1.2.0, 1.2.1 and 1.2.2-beta.1.** Anyone who can reach the miner over the network may be able to take full control of it. Do not install these releases on more miners. If you already run one, isolate it now. Changing passwords, including the `root` password, is not enough. [Read the security notice](SECURITY.md).

Custom firmware, dashboard, power control and mining software for the iPollo G1 Mini, a small Grin (Cuckatoo32) miner.

[Download](#download) · [Install](docs/user/installation.md) · [What works today](#what-works-today) · [Build](docs/developer/building.md) · [Research](https://github.com/holdengerr/iPollo-G1-Mini-Research)

![Dashboard from this repository, filled with made-up values](docs/images/dashboard-demo.png)

*The shipped dashboard with demo data, made by `tools/demo_page.py`.*

## Download

| Release | Use it for | Tested on hardware |
|---|---|---|
| [1.2.1](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/releases/tag/v1.2.1) | Existing installations, isolated from other networks | 8.4 hours of mining. The final image added a graph display fix, checked offline only |
| [1.2.2-beta.1](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/releases/tag/v1.2.2-beta.1) | Existing installations with no mining replies, isolated from other networks | Two 20-minute runs. Flashing the image was not tested |

> [!WARNING]
> No release is currently recommended for new installations. See the [security notice](SECURITY.md).

`main` holds newer work that is in no release. Building `main` does not give you 1.2.1.

## How it fits together

```mermaid
flowchart LR
  pool[Grin pool] <--> host
  subgraph board[Controller board, Linux on Allwinner H3]
    host[Mining program]
    web[Dashboard and API]
    power[Power control and guard]
    fans[Fan control]
  end
  host <-->|serial link, 4 Mbaud| g22
  power -->|I2C| g22
  subgraph hash[Hash board]
    g22[G22 controller, RISC-V] --> asic[G22 mining engine]
    g22 --> reg[Voltage regulator]
  end
  web --> host
  web --> power
```

The mining program gets work from the pool and checks and submits results. The G22's own small controller runs separate firmware that drives the mining engine and the voltages.

## What works today

| Part | Status |
|---|---|
| Lua mining program, dashboard, admin page | **Stable.** Shipped in 1.2.1 |
| Fan control, profile and voltage settings | **Stable.** Shipped in 1.2.1 |
| Automatic serial port choice | **Shown on hardware**, beta. One of three ports tested |
| 10 W standby, stop, start and restart without a reboot | **Shown on hardware**, 100 of 100 cycles. In no release |
| Guard that stops an unsupervised ASIC | **Shown on hardware**, once for one of its triggers. In no release |
| Native ARM mining program | **Shown on hardware** in short runs, with the factory-derived G22 firmware |
| Tuning engine | **Tested offline.** Runs on a PC, never changes a miner |
| Fully custom G22 firmware with its ARM host | **Built and tested offline.** Must not be installed yet |

[Every component, its source and its evidence](docs/components.md)

A miner running **only** project-written code on both chips, mining continuously, does not exist yet. The native ARM miner still uses G22 firmware derived from the factory image. An earlier hybrid mined for an hour in December with project code on both chips, but it needed the factory startup.

## Supported hardware

One board type has been tested: controller board `H3_REF_DDR3_16X1_4L_V1.0` with a single G22 hash board and an ISL68127 regulator. Other revisions may behave differently. [Compatibility](docs/user/support-matrix.md)

## Build and test

```sh
tools/build.sh all /tmp/g1-build      # every component that builds from source
python3 tools/ci/run_tests.py         # offline tests
```

Components build to identical files every time. The complete SD image does **not** build from this repository alone, because it needs factory files that cannot be shared. [Build guide](docs/developer/building.md)

## Find your way

| I want to | Go to |
|---|---|
| Install, recover or go back | [Installation](docs/user/installation.md), [Recovery](docs/user/recovery.md) |
| Use the admin page or profiles | [Admin guide](docs/user/admin-guide.md), [Profiles](docs/user/profile-guide.md), [Safe tuning](docs/user/safe-tuning.md) |
| Know what can go wrong | [Known limitations](docs/user/known-limitations.md) |
| Control power from my own software | [Power API](docs/developer/power-api.md) |
| Find the source of a component | [Components](docs/components.md), [Experiments](experimental/README.md) |
| Contribute | [CONTRIBUTING](CONTRIBUTING.md), [AGENTS](AGENTS.md) |
| Know what blocks the next release | [Release process](docs/developer/release-process.md#what-blocks-the-next-image) |
| Understand the hardware | [Research repository](https://github.com/holdengerr/iPollo-G1-Mini-Research) |

## Help

Open an issue with a support bundle from the admin page. Bundles hide pool names, but read yours before posting it.

No license has been chosen for this repository yet, so no reuse rights are granted beyond what GitHub's terms allow.
