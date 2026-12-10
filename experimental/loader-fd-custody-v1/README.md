# Experimental MCU loader fd custody

This is a **source-only offline experiment**. It does not replace `src/miner/native/custom-mcu-loader.c`, supply a production wrapper, or authorize a firmware load. It uses synthetic test images and contains no miner session receipts.

## Source and build pins

| Item | SHA-256 |
| --- | --- |
| Tracked production loader source `src/miner/native/custom-mcu-loader.c` | `19f4163f38e47394954518aec10088d13dfd7b6d6b32d5539a8a2da3db827d91` |
| Rebuilt original ARM loader | `b0c92ad684cdf2f1c5832e2ec37a781940ecc9bb660672fc31e5072b4a54189b` |
| Experimental source `custom-mcu-loader-fd-v3.c` | `75311aa369effa05dc7a154112a830a8cf5b524bd5a4d95910f3cd33893a4b72` |
| Experimental ARM output with the pinned compiler | `c8039540d4e27f3197aec683cd35c96789defa6cc423d29b005122d6c6eb8398` |

`build.sh` requires `ARM_CC` to point to the `arm-none-linux-gnueabihf-gcc` 15.2.rel1 toolchain used by `scripts/build-release-image.sh` (`gcc` version 15.2.1; compiler executable SHA-256 `0af12d35ae846a493129c7971ac87839951b0016ff194f411f4f057fb3dd0fa0` in the validated local environment). The script first rebuilds the original source using `-O2 -static -s -Wall -Wextra -Werror` and requires its exact binary SHA before building the candidate. It then runs the host-side fake-I²C suite. Outputs stay in ignored `.build/`; no binary is tracked.

## Candidate behavior

The optional `--app-fd N --expected-app-sha256 HEX --app-open-receipt ABSOLUTE_PATH` trio requires a sealed regular memfd. It duplicates and reads the descriptor into the existing app transfer buffer, checks the full SHA-256, then publishes an exclusive JSON receipt with PID, byte count and digest before any I²C transaction. Receipt creation walks an absolute parent path with `openat(..., O_DIRECTORY|O_NOFOLLOW)`, uses a held dirfd for `openat` of the final file, `fsync`s the file and the **same parent dirfd**, and rechecks parent/file identity before I²C. The original path-mode options and transfer, reset and CRC code remain in place.

**An open receipt is not transfer success.** It attests bytes copied into the loader buffer, before MCU transfer. If transfer later fails, the opened-only receipt may remain. If receipt publication or identity checking fails, the loader tries to unlink the receipt; cleanup failure can also leave an opened-only receipt. A reader must classify native exit and independent target CRC verification separately and never treat the receipt alone as a successful firmware load.

## Offline verification

The ten Python tests generate a small synthetic four-file firmware fixture and use a local fake-I²C shim. They compare original and candidate write streams and stdout in default path mode, compare fd mode with the original stream, check a pathname swap after fd sealing, an interrupted transfer, wrong digest, unsealed fd, existing receipt, relative receipt path, symlinked parent and a parent rename during receipt publication. The shim returns test-supplied CRC words; it cannot prove physical MCU behavior or electrical timing.

## Gates before any target integration

- A target-compatible producer must hand an immutable sealed fd to the actual ARM loader; target kernel and libc support are unverified.
- The loader image and both `.txt` map sidecars still use paths. Their byte custody and restoration identity need separate binding.
- A privileged actor can change a parent path after the final check or rename and restore it during the check. A qualified private parent, owner/boot binding and controller-side receipt retrieval are still required.
- Target storage admission and original recovery reserve, cooling/rail stops, sole hardware ownership and post-failure restoration are outside this package.

This directory contains no deployment command, target address, credential or physical test result.
