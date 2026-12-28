# G1 Mini 1.2.2-beta.1

> [!CAUTION]
> **Security problem in 1.2.0, 1.2.1 and 1.2.2-beta.1.** Anyone who can reach the miner over the network may be able to take full control of it. Do not install these releases on more miners. If you already run one, isolate it now. Changing passwords, including the `root` password, is not enough. [Read the security notice](../../SECURITY.md).

This beta addresses a case where the miner can connect to a pool and load MCU firmware but receives no decoded mining responses. Version 1.2.1 always opened ttyS1. This build checks the successful loader and status records from the current startup and selects ttyS1, ttyS2 or ttyS3 for MCU bus 0, 1 or 2 respectively. Conflicting records stop startup. Optional debug capture skips ttyS2 when mining uses that port.

CRC-valid status messages inside malformed results can now be recovered. When a partial result has waited 1.5 seconds, two consecutive status messages with valid checksums allow the parser to resume. A complete result is checked first. The receive loop now processes multiple complete frames in a single read and preserves incomplete frames until more bytes arrive. In an ARM Lua replay the previous loop decoded only one of three coalesced status frames followed by an empty read. The revised loop decoded all three.

## Compatibility

- The Linux mining service and Lua miner changed. The G22 application profiles, loader, work protocol and default 1872 MHz profile are inherited from 1.2.1.
- Physical testing covers bus 0. The bus 1 selection was replayed using a support log, and bus 2 was simulated. A physical bus 1 mining result is still needed.
- The delayed rail helper only supports bus 0, so this beta skips launching it for other routes. Missing rail data on those routes is expected. Fan tach wiring and GPIO behavior remain under investigation. Check physical fan operation and live temperature before leaving a miner unattended.
- Support bundles now include mining_uart and uart_runtime_rx_bytes. The latter counts bytes delivered to the runtime loop after the startup drain. If mining still fails, save a fresh support bundle and include whether fans are turning and which controller socket is occupied, if known.

## Hardware testing

Two earlier candidates stopped at 1872 MHz when live temperature updates went missing. The final build completed both runs on one bus-0 G1 Mini. All 60 samples per profile had a temperature reading, with no pool reconnects, submission errors or pool rejects.

| DDR and configured Vddr / Vcore | Duration | Accepted | Accepted/min | Peak chip | UART ACK / NACK |
|---|---:|---:|---:|---:|---:|
| 1872 MHz, 1300 / 1080 mV | 1200.57 s | 42 | 2.099 | 57.81 °C | 44 / 45 |
| 2100 MHz, 1480 / 1060 mV | 1210.95 s | 39 | 1.932 | 59.13 °C | 43 / 85 |

**Known issue.** Serial errors remain, including a burst at 2100 MHz. The host issued 43 and 83 CRC-related negative replies respectively, plus two duplicate-related negative replies in each run. These counters are separate from pool rejects. The new parser recovered 27 and 25 embedded frames and resumed after 3 and 2 partial results respectively. The longest sampled status ages were 13 and 9 seconds. The 2100 MHz run fell below 2 accepted shares per minute. These short samples do not establish which profile is faster.

The test used the packaged service and Lua files from temporary storage on a G1 Mini running the 1.2.1-test5 base. Network reconfiguration was skipped and firmware paths pointed to temporary copies. The complete SD flashing and first boot sequence has not been tested on hardware. Short runs establish functionality and do not predict long-term performance. Vddr values are configured targets.

## Installation and recovery

Use one image. Decompress the .img.gz before writing if your imager requires an uncompressed .img. Verify the matching SHA-256 in checksums.txt. This SD flasher writes internal flash. Save settings and retain a known working recovery image before flashing. Follow the repository installation instructions. The default is DHCP. Configure your pool and worker after startup. The previous stable release remains available.

## Reproduce the image

From the beta tag, use Linux with Python 3.14, squashfs-tools 4.7.5 and qemu-arm. Run python3 scripts/build-1.2.2-beta.1.py /path/to/G1M-1.2.1.img with the uncompressed official 1.2.1 release. The builder checks the input digest and verifies the extracted filesystem. Output is under dist/1.2.2-beta.1. The embedded build reference c9fa91c identifies the routing base before the receive-loop change. The public source is tagged v1.2.2-beta.1.
