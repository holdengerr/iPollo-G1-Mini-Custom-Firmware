# Matched-span source-loader setup control

**Offline contingency.** This profile remains held until the preceding matched-span source-entry experiment has a qualified physical result. Advance only if its executing words were independently verified before release, the bounded release attempt and actor custody are attributable, and its independent report did not contain the expected marker. A positive preceding witness calls for the smaller loader-to-app token control. An incomplete transfer, actor or readback record leaves the contingency held. No physical result is claimed for the setup profile.

The source loader jumps from `0x1000` to `0x1014`, retains the matched entry’s code and data spans, and runs the documented stock-loader clock and controller sequence before one aligned witness store. It publishes **`0x84de2b69`** through `0x4f000208` and parks at `0x1098`. It leaves the preceding entry and stock-tail witnesses distinct.

| Setup order | Operation |
|---|---|
| First control transition | Read `0x40000080`, clear bit `0x10`, write it back, then wait 10,000 register-only iterations. |
| Loader clock words | Write `0x4000010c=0x10001`, `0x40000110=0x33000000`, `0x40000114=0xc8`, `0x4000010c=0x10000`, then wait 10,000 iterations. |
| Second control transition | Write `0x40000080=0x64313`, then wait 10,000 iterations. |
| Host-port controller setup | Write `0x40000014=0xa38ab`, `0x4f00000c=0xf00`, `0x4f000010=0x80007e`, then `0x4f000014=0`. |
| Publication | Write the new witness at PC `0x1094` and self-loop. |

The physical clock and reset ownership of `0x40000080` and `0x4000010c–114` remains unresolved. The executing source contains no known `0x4100…` ASIC bank or work accesses, regulator transactions, UART, trap-vector or stack changes, or app handoff. These constraints do not establish ASIC isolation. The later stock `0x4f000004=0x10e00` write is omitted, as are target CRC computations. A negative cannot isolate the omitted write, or distinguish release, fetch, transaction progress and reporting visibility. A success would support this setup or its timing as relevant in the staged fixture. Earlier resident stock execution remains possible.

## External pinned inputs and repeatable build

Supply authorized local copies of the following files. The build checks both SHA-256 values. It checks the external stock loader's original instruction words as evidence and never copies its bytes into the source-built payload. The small source-owned application is a matched transfer input and is unreachable from the probe.

| External input | SHA-256 |
|---|---|
| Verified original Mini loader for instruction comparison | `edfd117fc98657d869a1ef9c44c7657d7677cbc1baa6ec41653179c835a55ab1` |
| Frozen first-staged source-owned application image | `99aede8afe7a91d207309f03552a252efe16f6039fcb939ee170387a0d547288` |

With the RV32 toolchain used by the [source-staged profiles](../g22-source-staged/README.md), native Linux `cc`, and ARM GNU 15.2.Rel1 for Cortex-A7 hard float, run this offline. Windows invokes the Linux tools through WSL. `--arm-prefix` supplies the ARM compiler prefix as seen by Linux, or it can be set through `G1_ARM_PREFIX`.

    python -B experimental/g22-matched-loader-setup-v1/build.py --stock-loader STOCK_BIN --app FIRST_STAGED_BIN

The default uses temporary storage. An optional new output directory must be outside the checkout. The emitted loader payload, host source, host executable and spot-checked build products match the held experiment hashes in `expected.json`. The prepared CRC quartet is `add386f2 / 8498c803 / b121d525 / 822d54da`.

## Readback and focused tests

The host source is generated from the pinned project native loader. It requires the original-shaped jump anchor and source-owned data anchor, then checks six selected words at `0x1018, 0x1030, 0x1058, 0x1078, 0x1084, 0x1094`. Those checks sample stages of the setup path. They do not verify every intervening word or the instruction fetch view.

The strict RV32I replay checks the exact setup order on two initial control values, three 10,000-iteration register-only delays, interruption during a modeled clock transaction, and a visible report without assumed store retirement. The native baseline and candidate replays use a fake descriptor and the exact pinned app and loader images. They verify all 1,450 baseline events plus 12 read-address and read events, an unchanged release request and four-second wait, and no release after an anchor mismatch, selected-word mismatch, or exhausted read. The 1,424 payload writes and six-read gate preserve the matched transfer envelope, but not necessarily on-wire or physical execution timing. No live archive, vendor firmware file, credential, or deployment wrapper is part of this source profile.
