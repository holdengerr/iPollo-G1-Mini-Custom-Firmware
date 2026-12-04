# Guarded stock-order clock reassertion after custom A4

This is a separately versioned, **source-only** throughput hypothesis. It is not a deployment package and contains no stock application prefix, vendor loader, flat image, private pool configuration or live receipts. The frozen hour-v8 and V9 continuation sources are unchanged.

The source replaces only the hour-v8 `continuous_init_support.c` compilation unit. After the existing custom ASIC reset, 16-position initializer and mode-one setup, it reads the scalar at RAM `0x6fdc`. If the value is not exactly 175 it publishes `0x4dc5ff01` through the established result word and parks. If the existing stock protection byte at `0x6de4` is active, it publishes `0x4dc5ff02` and parks. The admitted path issues the six stock-order application clock-control writes:

| Address | Word |
| --- | ---: |
| `0x40000100` | `0x00010001` |
| `0x40000104` | `0x33000000` |
| `0x40000108` | `175` |
| `0x40000118` | `0x00010001` |
| `0x4000011c` | `0x33000000` |
| `0x40000120` | `315` |

The stock writer uses `(scalar*18)/10` for the second scalar. The source uses a bounded 32-step RV32I divider because the frozen hour linker does not supply `__udivsi3`; the admitted scalar yields 315. It omits the stock routine's readback and diagnostic print. The guards are extra operations only on unqualified states. It does not add the stock governor cadence, change the host, modify regulators, alter work/result handling or continue READY polling after ACK. The `0x10000/0x10001` gate-bit meaning, physical clock-domain ownership and any accepted-work effect remain unresolved.

## Reproduce from authorized external evidence

Use Python 3.10+, the frozen hour-v8 build dependencies and RV32 toolchain, and an authorized evidence workspace containing the exact inputs pinned in `expected.json`. This repository does not provide those binaries. From the repository root:

```powershell
python -B experimental/g22-hour-v8-clock-reassert-v1/test_external.py --workspace C:\G1MiniReverse
python -B experimental/g22-hour-v8-clock-reassert-v1/build_external.py --workspace C:\G1MiniReverse
```

Both commands build only in temporary storage by default. The builder first verifies the external hour builder, original hour init source, frozen hour app and stock loader hashes, and its own source hash. It substitutes this single compilation unit at the frozen builder's exact source-list anchor, builds twice, compares every generated output byte and requires app SHA-256 `1b04ee14bdbbdb4dad93faf1f505c1a589bb8c0ab3271515c0ad2972d48e6359`, CRC quartet `ad029daa/2ec733c1/5f3eb671/fe5b9c7a`, code end `0x199a0` and session end `0x4664`. Add `--output ABSOLUTE_DIRECTORY_OUTSIDE_CHECKOUT` only to retain generated artifacts outside the source checkout.

The test verifies the frozen pre-seam bytes, sidecar, linked A4 call ordering, scalar/protection guards, six MMIO destinations, absence of an unresolved division helper and code/session bounds. Its no-effect and needed-reassertion cases are **synthetic alternatives**, not physical G22 results. A later 20-minute screen would need the separately reviewed hour V3 host, fresh hardware/cooling custody and original-only recovery; this source profile itself does not stage or control a miner. A short accepted-share count cannot establish a gain without a matched difficulty-weighted comparison, and there is no measured wall power or physical clock output here.
