# Experimental four-file MCU loader snapshot

This is a **source-only offline experiment**. It leaves `src/miner/native/custom-mcu-loader.c` unchanged and contains no firmware image, staged binary, miner address, credential, target adapter, or deployment command. The loader candidate comes from the independently reviewed local four-snapshot package. Physical use and Short20 storage admission remain **HOLD**.

## Why this exists

The original loader reads `Mini-G22.bin` and `Mini-G22-Loader.bin` into process-owned buffers before transfer. This candidate adds an optional mode that opens and hashes all four firmware inputs, including the two map sidecars, through a no-follow directory walk before device access. It parses map bytes from those snapshots, uses the same binary buffers for the original `write_app`/`write_loader` path, and publishes a `mcu-loader-four-open-v1` receipt with PID, SHA-256 and byte count for each input. The source delta can be reviewed against the pinned tracked original loader.

The receipt describes **bytes opened**, not successful MCU transfer. A failed transfer may leave an opened-only receipt. Any later integration must separately verify native loader exit, original CRC quartet, `stage=verify result=ok`, owner/boot scope, and recovery. The receipt has no built-in boot, stage, ledger or restore binding.

## Source and build pins

| Item | SHA-256 |
| --- | --- |
| Tracked original loader source | `19f4163f38e47394954518aec10088d13dfd7b6d6b32d5539a8a2da3db827d91` |
| Rebuilt original static ARM loader | `b0c92ad684cdf2f1c5832e2ec37a781940ecc9bb660672fc31e5072b4a54189b` |
| Experimental source | `8b2c7bcf7635192f8c7bd8925b0840f42a00357f5fa3d12540d71f1339c402f5` |
| Rebuilt experimental static ARM loader | `62eb76abdfef5eb088a8abbe990063e80c7870ccd216b1f29927946c71912187` |

`build.sh` requires `ARM_CC` to point to the ARM GNU 15.2 `arm-none-linux-gnueabihf-gcc` toolchain and checks both static ARM output hashes. It compiles host and dynamic ARM fake-I²C test binaries into ignored `.build/`, then runs the tests and source manifest check. The repo tracks only source, tests and documentation.

```sh
ARM_CC=/path/to/arm-none-linux-gnueabihf-gcc sh experimental/loader-four-snapshot-offline-v1/build.sh
```

The ten local tests generate four tiny synthetic firmware inputs. They check original default-path parity, exact four-snapshot fake-bus parity and receipt fields, pathname replacement after snapshot, wrong application or map SHA, preexisting/missing/symlinked receipt parent, interrupted transfer with an opened-only receipt, and dynamic ARM QEMU fake-I²C parity. The fake bus supplies expected CRC words; it does not perform an electrical MCU transfer or independently verify firmware execution.

## Remaining gates

- Four inputs are snapshotted sequentially. Exact hashes identify the selected byte set, but this is not a simultaneous filesystem snapshot. Mid-read races and target filesystem failure behavior require separate qualification.
- The no-follow directory walk, receipt `fsync`, and original transfer were tested locally. The production ARMv7 kernel, JFFS2/tmpfs behavior, actor ownership and storage headroom are not qualified by these tests.
- A future off-device supervisor must bind the actual loader PID, boot, owner, stage, ledger and restore identities to this receipt, then obtain it independently. The earlier fake fd-custody protocol expects a different receipt schema and cannot be used unchanged.
- The source package has no target launch wrapper. The held Short20 wrapper in the local research workspace is not included or made executable here.
