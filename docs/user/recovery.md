# Recovery

## Web recovery

Use the Admin page:

- `Restore Safe Profile + Restart`

## Manual fallback

If the web UI is unavailable:

1. Boot a known-good release image from SD.
2. Reflash internal SPI-NOR.
3. Reboot and return to the supported admin flow.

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
