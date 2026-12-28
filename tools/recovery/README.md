# Offline component rebuilds

Run from this directory with a local copy of the firmware Git repository. The script extracts immutable source paths from Git objects into a **new** directory. It does not use working-tree edits, contact equipment, execute target programs, install files or enable a service. The default is the stable helper set. Use LF line endings for the script and checksum manifest.

| Mode | Git object | Output checked |
|---|---|---|
| stable | v1.2.1, `511c6d910a1bac8ce340ee593359044ecb533050` | MCU loader, MCU reader, rail monitor, fan tachometer and PWM helpers |
| beta | v1.2.2-beta.1, `505e656360fd9370d91e43a922d2f3f40772a3e6` | Same five helper names |
| native | PR 60, `3885d64cc4be2a4d3257bdfa58ff4b61a4b4ebef` | R32 and opt-in R39 native host, probe, service, owner descriptor |
| power | PR 58, `c9423538643d7c9632fd5e384cc3c5ccac10e548` | Seven power-package payloads including g1ctl, guard, startup and CGI |
| all | All four revisions | 25 file hashes |

## Prerequisites

Use x86-64 Linux, Bash 4+, Git, GNU tar, coreutils, findutils, diffutils, awk, grep, sed and a POSIX shell. Use the original Linux package layouts including target sysroots, static libraries and binutils. Absolute compiler paths or commands on PATH work. For stable, beta or native use Arm GNU Toolchain 15.2.Rel1 x86_64-arm-none-linux-gnueabihf (GCC 15.2.1 build arm-15.86). Power requires OpenWrt SDK 25.12.0 sunxi/cortexa7 musl EABI for Linux x86-64 (GCC 14.3.0 r32713-f919e7899d). The script checks compiler versions, target triples and the resulting bytes.

Use a repository containing the requested commit objects. A single-branch checkout may lack the PR revisions. The portable Git archive must retain both PR tips and the two tags. Verify a pin with `git -C "$repo" cat-file -e '3885d64cc4be2a4d3257bdfa58ff4b61a4b4ebef^{commit}'` before an offline transfer. The repository should be a normal local clone or bare mirror. A ZIP of main alone cannot supply these objects. On WSL, a linked worktree created with Windows Git can contain an incompatible absolute gitdir path. Use its primary repository instead.

```bash
repo=/path/to/iPollo-G1-Mini-Custom-Firmware
export ARM_CC=/path/to/arm-toolchain/bin/arm-none-linux-gnueabihf-gcc
export MUSL_CC=/path/to/sdk/staging_dir/toolchain-arm_cortex-a7+neon-vfpv4_gcc-14.3.0_musl_eabi/bin/arm-openwrt-linux-muslgnueabi-gcc
bash rebuild.sh "$repo" /path/to/new-build all
```

For stable helpers only, omit the last argument and MUSL_CC. For power only, pass `power` and omit ARM_CC. Choose a fresh output directory outside the repository for each run. The output records revisions, extracted inputs under source/, per-track payloads, expected hashes and SHA256SUMS. A nonzero exit or incomplete manifest is a build failure. The script also compares each native manifest with its original source pin. The power path compiles the production C files directly with the committed compiler flags, skipping the native driver test and invoking only the packaging script. That upstream packager writes a timestamp-sensitive tar in the extracted source directory. The verified unit is the payload content. Archive timestamps, ownership and mode bits are outside the file hashes.

## Interpretation

The stable and beta helpers yielded identical digests across the two tags. These are reconstruction references. Historical installed bytes were not independently established for those five files. The fan helper sources are compiled with the same flags for source recovery. The tagged image builder copied pre-existing fan binaries instead, so their equivalence remains unverified. All eight native outputs matched their source pins. The seven power payload hashes matched the archived power package manifest. R36 used the R32 native executable with the tuned G22. R39 adds capture and has no physical qualification. Neither native mode includes a commissioned custom MCU.

This process does not reconstruct a complete vendor-derived flash image. The tagged image scripts also use external stock image and SquashFS inputs, extracted OpenWrt helpers (including fan binaries), v028 config, policy, debug and boot scripts, MCU base and profile images, and conditional release-sync inputs. Retain authorized inputs with private provenance and hashes. Compilation cannot establish compatibility, thermal protection, measured throughput or readiness to deploy.
