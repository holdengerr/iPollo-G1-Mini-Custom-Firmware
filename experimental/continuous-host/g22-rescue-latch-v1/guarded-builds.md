# Guarded G22 comparison builds

Use the same Timer0 bank interrupt guard, stop mask, polled Timer3 handoff, ADC domain checks and queue journal on both sides of the late READY comparison. Keep the normal scheduler. The optional result-first scheduling policy is a separate variable.

| Offline GCC 14.2.0 RV32I link | Code bytes | Code SHA-256 |
|---|---:|---|
| Guarded control | 28520 | fa7cae67afbfe3be62967f3a50a22e89882991d61f71b92acf0020aeac113072 |
| Additional check before rescue | 28612 | b53012a2a0c45a35b54c5a89602951405a6dc0990b7cfb82be7e7921005124fe |

The staged sources differ only in mcu/async_runtime.c. Check the actual linked build's calibration source after applying the ADC guard. SHA-256 ff7cc086bc38e2d09990003bdd00edc377a49bb467676432ef73199ed21d39fa in both builds. Changing only the application module's source preparation function missed the linker's separate function binding on the first attempt. Discarded those results.

Both links retain the 480-byte audited stack bound, 2560-byte session and 768-byte partition gap. Disassembly checks cover the returning bank interrupt, counter and timeout paths, mailbox fences, masked foreground transition, clock check before Timer3 claim and peripheral ownership sequence. They do not establish physical interrupt latency or continued service.

**Neither image is a timer-only experiment or a deployment candidate.** The clock provider remains unavailable. The foreground refuses ARM and RUN, but the handoff can already reset ASIC gates, initialize banks and configure mode before entering the foreground. This ordering rules out using these builds as a passive clock observation. No physical change or performance result.
