# Held source-only G22 packages

This subtree builds two offline research profiles from the custom-firmware checkout. It reuses `experimental/g22-bootstrap` and the native host loader source. Neither image contains a vendor binary prefix. No prebuilt image, operating data, hardware capture, or credential is an input. The build has no miner access, device operation, or deployment command.

| Profile | Purpose |
| --- | --- |
| `first-staged` | The source-issued loader runs at `0x1000`, uses its established MCU clock and address-port setup, and passes two register tokens to a minimal application at `0x10000`. The app publishes `0x674c1101` when both tokens match and does no UART, regulator or ASIC work. |
| `source-async` | The same loader starts the project bootstrap, Timer0 and source UART A4 gate. The gate requires the pinned eight-byte A4 request before initiating reconstructed ASIC setup and entering the timer-serviced, eight-generation async runtime. The three former fixed stock-PC calls use linked source implementations. |

## Build and review

Run `python -B experimental/g22-source-staged/build.py` from the checkout. On Windows, the existing bootstrap tool locator uses the installed RV32I compiler or `G1_RISCV_TOOL_BIN`. On Linux, provide the pinned toolchain on `PATH` or via the same variable. The offline validation also uses Linux `cc` and `qemu-riscv32`, invoked through WSL on Windows. Run with `--output PATH` to retain both verified packages in a new directory. The default validates in temporary storage and prints JSON receipts. `expected.json` pins the ELF files, flat payloads, exact native sidecars, CRCs, and differential receipts. Generated linker maps can contain local toolchain paths and have their own output manifest.

The original host loader preparation logic rejects the old `.text`-only forms before opening any bus. The regression test constructs the same rejected byte lengths and maps from source, so it needs no old firmware image. The corrected app file places code at `0xd000` over the application data base `0x3000`. Loader data maps to `0x1f000` at file offset `0x1e000`. The stock-compatible write loops use EOF for app code and loader data, so each file ends at its declared transfer limit. The host-source fixture runs the exact native parser and write loops with a fake descriptor and checks all transferred addresses and words. The first-staged instruction model and source-async MMIO fixtures are offline and model silicon responses.

The source-async comparison uses the pristine v3 runtime sources and the source checkout’s identical ASIC body. It derives the exact frozen hybrid Timer0 wait by reversing the only change in the common runtime and verifying the resulting source hash. The differential checks compare the ordered modeled transactions for the same workload and sensor/backend inputs. They cannot establish that cold source startup creates the same physical rail, clock, UART, or interrupt state as stock startup.

## Qualification and provenance

The known warm-reset sequence exposed resident stock application startup before host download. A future first-staged token result applies to the staged release, and excluding earlier stock execution requires independent reset-to-entry evidence. Source async additionally needs live Timer0 and UART timing evidence, final rail and clock observations, and separately reviewed host, loader, and restoration pins. This import is held for offline review.

The staged loader, bootstrap and runtime include research implementations derived from reverse-engineering observations of vendor firmware. `source_async/reference` retains the project's frozen async v3 source and test fixture. The local RV32I model is adapted from the project's diagnostic suite with the build-time image dependencies removed. Native-source tests include the host loader already tracked in this checkout. This import makes no license grant or claim about redistribution rights. Review provenance and derivative-source licensing before any public distribution. See the existing `experimental/g22-bootstrap/README.md` for baseline provenance.
