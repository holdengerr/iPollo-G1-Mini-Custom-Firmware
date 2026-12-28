# Building

Two different things can be built. **Components** build completely from this repository. The **SD image** does not.

## Components

```sh
tools/build.sh COMPONENT NEW_DIR
```

| Component | Makes | Compiler |
|---|---|---|
| `helpers` | loader, controller reader, rail monitor, fan tachometer, PWM helper | ARM GNU |
| `native` | native ARM mining program, builds `r32` and `r39` | ARM GNU |
| `power` | standby package: `g1ctl`, `g1power`, guard, web API | OpenWrt SDK |
| `custom` | custom G22 firmware (R40) and its ARM host (R41), for review only | ARM GNU and RISC-V |
| `all` | all of the above | all three |

The script compares every output with [`tools/build.expected.sha256`](../../tools/build.expected.sha256) and fails on a difference. It installs nothing. If you change a source file on purpose, update that file in the same commit.

### What you need

A 64-bit x86 Linux system (Ubuntu 24.04 and WSL are used here) with Bash, coreutils, GNU patch, Git and Python 3.13 or later, plus these exact compilers:

| Compiler | Version | Variable | SHA-256 of the archive |
|---|---|---|---|
| [ARM GNU, `arm-none-linux-gnueabihf`](https://developer.arm.com/-/media/Files/downloads/gnu/15.2.rel1/binrel/arm-gnu-toolchain-15.2.rel1-x86_64-arm-none-linux-gnueabihf.tar.xz) | 15.2.Rel1 | `ARM_CC` | `3c65d820a6b8f677f8f6fbfc749fe00a4f16dde12341436c9df5b7092a47c0fb` |
| [Espressif `riscv32-esp-elf`](https://github.com/espressif/crosstool-NG/releases/download/esp-14.2.0_20251107/riscv32-esp-elf-14.2.0_20251107-x86_64-linux-gnu.tar.xz) | 14.2.0_20251107 | `G1_RISCV_TOOL_BIN` (its `bin` folder) | `1d3a1b6a064686d9b77c4db7731f82e26c072e312e27969c45fe96410ecb2671` |
| [OpenWrt SDK, sunxi/cortexa7](https://downloads.openwrt.org/releases/25.12.0/targets/sunxi/cortexa7/openwrt-sdk-25.12.0-sunxi-cortexa7_gcc-14.3.0_musl_eabi.Linux-x86_64.tar.zst) | 25.12.0, GCC 14.3.0 | `MUSL_CC` | `ed032cd4967e4d9f16309478d98ac833ed25140bd74e90e27721bdb58dbcad27` |

Clone with Git. Keep LF line endings, because some builds check source hashes.

## Tests

```sh
python3 tools/ci/run_tests.py                # runs what your system supports
python3 tools/ci/run_tests.py --strict       # fails if anything is skipped
python3 tools/ci/check_repo.py .             # links, private data, stray binaries
```

The list is [`tools/ci/tests.txt`](../../tools/ci/tests.txt). A full run also needs Lua 5.1, Node, `qemu-arm`, the Python package `capstone`, and a copy of the research repository named by `G1_RESEARCH_REPO`. On Linux the tests run without network access.

GitHub Actions runs all of this on every pull request and builds each component twice. No job contacts a miner, installs firmware or publishes a release.

Some older experiments have test scripts that are not in the list. They need private recordings or factory files, or they check a revision that has since been replaced. Their folders say so.

## The SD image

| Script | Starts from | Reproduces |
|---|---|---|
| [`build-1.2.2-beta.1.py`](../../scripts/build-1.2.2-beta.1.py), run at tag `v1.2.2-beta.1` | The published 1.2.1 image | The beta image. Anyone can run it |
| [`build-release-image.sh`](../../scripts/build-release-image.sh) | Factory files and several unpublished files | A 1.2.1-style image, only in the original workspace |

So this project can claim reproducible **components**. It cannot claim a reproducible **full image**.

### Factory files

These belong to the manufacturer and are not distributed here. Take them from your own miner or its SD update image, put them where the script expects them, and compare the hash before building.

| File | SHA-256 |
|---|---|
| `iPolloG1-TFcard-sysupgrade-squashfs-firmware.img` | `4ea6441ac2e9c2055012f1fbfca92ed64e030dd6f2103bcd78b71db127944116` |
| `root_squashfs.img`, taken from it | `763535187d75a2aa24df4fc75b9bc1544ca536cf7849848cf0384f48a6a0ef79` |
| `Mini-G22.bin`, the factory G22 firmware | `4c8a4e27dae159fbb9785dc711ec4f823d4b74d68a43844e39fc6bce5032d3b1` |

```sh
sha256sum iPolloG1-TFcard-sysupgrade-squashfs-firmware.img root_squashfs.img Mini-G22.bin
```

A different hash means a different factory version. Nothing here has been tested with one. `build-release-image.sh` does not check these hashes itself yet.

### SSH access

The image builder adds no SSH key. To add your own, set `SSH_AUTHORIZED_KEY_FILE=/path/to/key.pub`.
