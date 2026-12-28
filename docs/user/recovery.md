# Recovery

> [!CAUTION]
> **Security problem in 1.2.0, 1.2.1 and 1.2.2-beta.1.** Anyone who can reach the miner over the network may be able to take full control of it. Do not install these releases on more miners. If you already run one, isolate it now. Changing passwords, including the `root` password, is not enough. [Read the security notice](../../SECURITY.md).

## Web recovery

Use the Admin page:

- `Restore Safe Profile + Restart`

This restores the power profile only. It does not remove the problems in the security notice.

## Manual fallback

Reflashing 1.2.0, 1.2.1 or 1.2.2-beta.1 brings back the problems in the [security notice](../../SECURITY.md). Keep the miner isolated while you recover it and afterwards.

If the web UI is unavailable:

1. Boot a known-good release image from SD.
2. Reflash internal SPI-NOR.
3. Reboot and return to the supported admin flow.
4. Enter your own pool account again. After reflashing or resetting 1.2.0, the [preset account](../../SECURITY.md#check-pool) is back.

## Recovery Philosophy

The current public release keeps recovery simple:

- safe profile is the single supported fallback
- there is no dynamic known-good slot in the supported UI flow
- operators doing aggressive tuning should expect to return to the safe profile when recovering

## What recovery can and cannot do

| Problem | Way back | Limit |
|---|---|---|
| Bad profile or tuning | Safe profile in the admin page | Needs the web page |
| Web page or Linux does not start | Boot a working image from SD and flash it again | Needs a working boot loader |
| G22 does not answer after a load | Power off at the wall for a minute, then start | Clears a controller held in reset or stuck |
| Core voltage output switched off by the regulator's own protection | Power off at the wall | The regulator can only be reached through the G22 |
| Damaged boot loader | None in this project | Needs an external flash programmer |

The last three rows follow from the design and data sheets, not from tests.

The images here do not write to the G22 permanently. Its program is loaded again at each start.
