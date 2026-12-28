# Experimental ARM file-size cap helper

This is a **source-only offline experiment**. It does not replace a production helper, alter the MCU loader or host, contain a staged binary, or provide a deployment command. Physical use remains **HOLD**.

The reviewed source is a minimal ARM EABI `setrlimit(RLIMIT_FSIZE)` and `execve` adapter. It accepts only the decimal per-file limits `4096`, `16384`, `65536`, `1048576`, and `1310720`, and requires an absolute child executable path. Invalid invocation returns 2; a failed `setrlimit` returns 125; a failed `execve` returns 127. Once the child starts, its native exit is preserved. It places the same limit on each inherited regular-file output, not on the total bytes of the process tree, other receipts, relay data, or the ledger.

## Reproducible offline build

The source SHA-256 is `07c4cb7be0f4a0a0cd73ae61c4ae32f383480f1d0940707ddab0c53147899576`. `build.py` pins the reviewed ARM GNU 15.2 compiler and linker bytes, builds twice into a temporary directory, and requires an identical 644-byte static ARM image with SHA-256 `635c7ceab2998d90977ea20599cf2c5bd59945b112b17906b57f21ed9e381496`. It leaves no binary in the repo.

```sh
ARM_CC=/path/to/arm-none-linux-gnueabihf-gcc python3 -B experimental/limit-file-cap-offline-v1/build.py
cd experimental/limit-file-cap-offline-v1
ARM_CC=/path/to/arm-none-linux-gnueabihf-gcc python3 -B -m unittest -v test_cap
```

The tests use local `qemu-arm` and synthetic children. They exercise all five accepted limits, malformed or unsupported values, relative/missing child paths, child exit and environment forwarding, and a 4,096-byte file ceiling. QEMU uses the host kernel's ARM syscall emulation; this does not establish behavior on the G1 Mini's physical kernel, BusyBox or filesystems.

## Integration boundary

The local research workspace assembled an **inert** PR28 Short20 archive in which this 644-byte helper replaced the incompatible legacy helper. Its wrapper still exits 21 before target access. At the saved historical `/tmp` point, selected writer allowances exceeded theoretical remaining space by 217,617 bytes before additional receipts and metadata. Owner/boot/off-device receipt binding and target ABI are also unresolved. This public package has no wrapper, stage archive, original restore set, or target adapter. It must not be treated as storage admission or a qualified mining stage.
