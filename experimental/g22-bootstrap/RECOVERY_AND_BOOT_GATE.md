# Recovery contract and first-executable gate

## Current decision

**CONDITIONAL, not ready for physical dispatch.** The source-only loader and app compile, but the existing stock-compatible transfer does not prove that the resident stock application was prevented from running before transfer. The host's ability to download a newly built loader with zero-length data sidecars is also unqualified. Use the demonstrated original recovery path until these questions are resolved by a bounded physical qualification.

## Required first-executable evidence

One physical qualification should establish a reset/download sequence with all of the following jointly observed:

1. The target processor is held from resident application execution while the image-loading interface remains responsive.
2. The source-built loader and app bytes are written and independently verified in their intended memory ranges.
3. Release selects the source-built loader at `0x1000`, then the source-built app at `0x10000`, before any resident stock app entry.
4. A synchronized bus or equivalent trace excludes earlier stock rail/clock/ASIC transactions, rather than inferring absence from a missing UART banner.
5. An external reset and original-image recovery still work when the custom app is parked or stuck on a bus transaction.

The exact physical core reset domain, ROM/loader I²C ownership, boot-source selection and traceable first PC are unknown. If the I²C endpoint disappears while the core is held, reset-held loading is not viable without a different boot mechanism. A spare assembly could reduce recovery risk but is not a prerequisite imposed by this source package.

## Runtime and restoration contract

The default held image emits entry `0x46430001`, bootstrap-complete `0x46430002`, then explicit stop `0x4643ee01`. Failure is `0x4643f000 | boot_result`; trap failure is `0x4643ff01`; an exhausted source-only Timer0 wait publishes `0x4643ff02` and parks. The unqualified work profile additionally emits `0x46430003` after ASIC initialization and then uses the dynamic work markers. These values occupy the established host-readable loader-code CRC word `0x4f000208`, so a native loader CRC mismatch is expected once the app publishes a witness and must be classified separately from transfer integrity.

No software timeout can rescue a blocked regulator, clock, ADC or ASIC MMIO load. A regulator failure may leave partial commands applied. Recovery therefore requires a separate host or fixture owner that can isolate power if needed, reset the G22, reload the verified original loader/application through a known-good route, and verify rail telemetry, original image identities, one UART owner and accepted work under the established profile. The source-built loader/app must never be the only recovery mechanism. Keep same-boot monotonic timestamps, original and experimental CRCs, raw bus/serial evidence and failure markers.

The currently tested production profile is 2100 MHz DDR, configured 1480 mV Vddr target and 1060 mV Vcore. The configured Vddr target has no independent physical measurement. Before allowing the source-only app to issue ASIC RUN, independently verify the actual regulator outputs and thermal interpretation under the selected board branch; the bootstrap's `final_rail_write_readback_qualified=false` records this unresolved condition.
