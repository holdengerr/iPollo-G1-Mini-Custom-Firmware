# Source long-run generation-241 ACK marker repair

**Status: source-only offline candidate; physical dispatch HOLD.** This package builds the source-owned G22 application and source loader from tracked repository files. It contains no stock firmware image, private capture, target credential, device address, or deployment script. Generated build products stay in the ignored `build/` directory.

## Problem and exact change

The long-run MCU emits a full-generation `0x4de10000 | generation` witness after its 186-byte CMD04 for generation 241 and later. The paired 260-generation host requires that exact witness before sending CMD05. The MCU then calls `timer3_step()` in the same foreground turn. A pending Timer3 event can replace the full-generation witness with an event word that identifies only the low eight generation bits. The host rejects that word for 241+, so a valid proof can be left awaiting ACK. This race is demonstrated in a hosted source replay; it has not been observed on the physical G22.

The sole runtime delta from the reviewed long-run parent is one condition in `timer3_step()`: while `ASYNC_ACK_PENDING` and generation is 241 or greater, the function still acknowledges Timer3, updates control/GPIO and event counters, but does not publish the lossy Timer3 diagnostic word through `0x4f000208`. Generation 1–240 behavior, `ASYNC_RUNNING` diagnostics, and stuck-high/event-cap terminal markers remain. The complete source bootstrap still writes regulator targets, clock scalars and ADC setup, then performs A4 and ASIC initialization; this package is not a passive diagnostic.

## Build and regression

Run `python -B test.py` in this directory. It rebuilds twice from the tracked sibling [`g22-bootstrap`](../g22-bootstrap/README.md) and [`g22-source-staged`](../g22-source-staged/README.md) sources, verifies 18 generated artifact hashes, and runs a hosted core replay. The replay forces Timer3 immediately after RESULT on distinct challenges 239–250. The old one-condition baseline fails at generation 241; this candidate retains the full ACK marker while Timer3 hardware service continues. It also checks wrong and correct ACK progression and the unchanged Timer3 terminal fault markers. The builder runs the repo-native loader-compatible packet replay. The executable and loader are source-built; neither is physically qualified as first executable.

The generated 69,836-byte `Mini-G22.bin` has SHA-256 `89ce434bb7f6551ffc0a973f3eeba1d0582859c2a13cbd3dff9bf2299c833840` and app-code CRC `0x1d74f0c0`. Its ELF, packed application and sidecar match the separately reviewed local candidate byte-for-byte. The source-loader image SHA-256 is `cc592d594061067830872078cd8e3854a04c113af011fb104b6b01ec7bd6a866`; it is independently built from the tracked `first_staged` source. The linked application ends at `0x140cc`; session RAM ends at `0x466c`, below the `0x5000` stack bottom.

## Physical gate

The existing source first-fetch, regulator and clock behavior, PAGE1 core-rail telemetry, A4 mailbox timing, storage admission, cooling, ownership and external recovery remain unqualified. The 260-work host and this MCU image must be reviewed as an exact pair before any later hardware run. The finite `MAX_TURNS` stop remains and no four-hour MCU lifetime has been measured. Offline success does not establish ASIC proof rate, pool acceptance, power or profitability.
