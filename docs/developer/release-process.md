# Release process

## Five separate tracks

Only the first is a firmware release. The others must never be described as one.

| Track | Now | May be called |
|---|---|---|
| 1. Firmware image | 1.2.1, and 1.2.2-beta.1 as a pre-release | Release |
| 2. Power management, `src/standby` | Proven on one miner, installed by hand | Tested add-on |
| 3. Native ARM mining | Short attended runs | Experiment |
| 4. Project-owned G22 firmware (R40/R41) | Never run | Source for review |
| 5. Tuning and research tools | Run on a PC | Tools |

## What blocks the next image

| # | Blocker | What clears it |
|---|---|---|
| 1 | The root SSH password is `admin` in every image, and the web page does not change it | One password setting for both, or password login off |
| 2 | Images up to 1.2.2-beta.1 carry a developer SSH key | Fixed in the builder. Needs a new image, and a check of its contents |
| 3 | The builder reads files that are not in this repository: configuration, policy, debug and boot scripts, `custom-serialctl`, `custom-miner-bootcheck`, two setup tools and three G22 profile images | Publish or rebuild each one, or remove the need for it |
| 4 | The shipped fan helpers were copied from an older image and do not match a build from this source | Build with `BUILD_FANTACH_FROM_SOURCE=1` and a source-built PWM helper, then test all four fans on a miner |
| 5 | The builder does not check the factory files it is given | Compare the hashes in [the build guide](building.md#factory-files) before use |
| 6 | Flashing and first boot of the beta image have not been tested | One flash, first boot and recovery on a miner |
| 7 | Pull requests [64](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/64) and [65](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/65) change cooling faults and start-up | The hardware tests listed in each |
| 8 | No overnight run has been recorded for a release candidate | One overnight run on the default profile |
| 9 | No license, and the image contains vendor files | A decision by the owner |

Beyond these, power management needs a decision on whether it belongs in the image. Tracks 3 and 4 are not candidates.

## Versions

- `MAJOR.MINOR.PATCH`. A patch fixes, a minor adds, a major changes settings or upgrade steps.
- `-beta.N` for anything not yet through every release check. Publish it as a GitHub pre-release.
- `-testN` is for local builds. Never tag or publish one.
- Tag the exact commit that built the image. Never move or reuse a tag.
- Experiments use their own revision names (`r32`, `R40`) and get no version tag.

## Changelog

Every change that a user would notice gets a line under **Unreleased** in [CHANGELOG.md](../../CHANGELOG.md) in the same pull request. Say if it was only tested offline.

## Before publishing an image

1. `tools/build.sh all` and the strict test run pass from a fresh clone.
2. Unpack the finished image. Confirm that it holds no private key, authorized key, pool login or development address.
3. On a real miner: flash, first boot by DHCP, login, password change, pool save, profile change, safe recovery, restart, reboot.
4. Mine for 8 hours and once overnight on the default profile. Record both in the [qualification matrix](../user/qualification-matrix.md).
5. Confirm that mining works with rail telemetry and debug readback absent.
6. Flash the previous release over the new one, and confirm that it still mines.
7. Fill in the [release notes template](../user/release-notes-template.md). Record version, date, commit, hashes and what was **not** tested.
8. Publish the image, checksums and notes on GitHub. Commit only the notes and metadata to `releases/`.

Never commit vendor images, extracted root filesystems, raw recordings or built images.
