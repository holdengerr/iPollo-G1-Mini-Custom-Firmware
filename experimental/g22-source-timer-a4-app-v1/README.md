# Source Timer0/A4 application diagnostic

This experiment builds an RV32I application at `0x10000` from the tracked
`g22-bootstrap` entry, UART and Timer0 source and the tracked
`g22-source-staged/source_async/handoff.c`. It has no vendor application or
loader bytes in its source or output package. It performs no regulator, ADC,
application-clock, ASIC or work operation.

The application reports entry, Timer0 progress, exact eight-byte A4 receive,
eight reply FIFO stores and completion through the established reporting word.
It also reports separate timer, receive, transmit-ready and trap failures.
These are instruction-level witnesses: FIFO stores do not establish bytes on
the wire, and a visible store does not establish later instruction retirement.

## Build and focused replay

From this directory on the project Windows workstation:

```powershell
python -B build.py
```

The builder uses the tracked RV32I model in
`../g22-source-staged/first_staged/model`, pins every source input by SHA-256,
compiles with the pinned ESP RV32I toolchain, and runs strict-MMIO success and
failure replays. `G1_RISCV_TOOL_BIN` may point to another compatible toolchain;
the final image hash check will reject different output. Outputs go to the
ignored `package/` directory. A complete rebuild reproduces the independently
reviewed packed app SHA-256:

```text
111248e900de7a16fb6022a91ebb29ba58d2bdde4da9397102b69b973ef81b94
```

The app code is 1,460 bytes; its app-code/app-data CRCs are `89ae401c` and
`8498c803`. The packed app includes a four-byte data-span fixture but does
not read it. The application sidecar and exact code, ELF, map and disassembly
are regenerated with the image. The reviewed offline source and machine
audit is in the separate coordination record
`outputs/parallel-engineering/asic-engine/g22_source_timer_a4_app_v1/`.

An **optional** compatibility mock accepts an externally supplied, separately
verified stock Mini loader and sidecar:

```powershell
python -B build.py --loader-bin <path-to-stock-loader-bin> --loader-sidecar <path-to-stock-loader-sidecar>
```

Both files are SHA-pinned before use. The mock checks the native loader
parser, exact app and loader transfer words, and the four CRCs. It does not
contact a device. No stock binary is included or needed for the default build.

## Qualification boundary

This is an **offline application-only diagnostic**, not a deployable miner.
The proposed physical fixture would still use the verified stock Mini loader
for transfer and entry. Physical Timer0 timing, A4 UART wire behavior, marker
persistence and first executable selection have not been established. Resident
stock startup before image transfer, source loader, board and rail selection,
clock/ADC setup, ASIC initialization and continuous accepted work remain
separate dependencies. No physical dispatch follows from this source package.
