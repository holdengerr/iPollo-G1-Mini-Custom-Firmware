# Admin Guide

> [!CAUTION]
> **Security problem in 1.2.0, 1.2.1 and 1.2.2-beta.1.** Anyone who can reach the miner over the network may be able to take full control of it. Do not install these releases on more miners. If you already run one, isolate it now. Changing passwords, including the `root` password, is not enough. [Read the security notice](../../SECURITY.md).

This page describes the supported control surface exposed by `admin.html`.

## Login

- default username: `admin`
- default password: `admin`
- login is cookie-based in the browser
- change the password after first boot. This alone **does not secure the miner**, even if you change the `root` password too. [Keep it isolated](../../SECURITY.md)
- this is the web password only. [SSH has its own](known-limitations.md#remote-access), and changing one does not change the other

## Pool

You can edit:

- coin
- pool URL
- wallet / worker user
- password

The wallet or worker name decides who is paid. Check that it is yours, above all on 1.2.0, which [comes with an account that is not yours](../../SECURITY.md#check-pool).

Supported actions:

- `Save Pool`
- `Save + Restart Miner`

## Cooling

Configurable values:

- target temperature
- hard temperature
- minimum fan percent
- maximum fan percent

Current public defaults:

- target temp: `65 C`
- min fan: `50%`

## Network

Supported modes:

- `DHCP` by default
- `static` if explicitly configured

Static mode allows:

- IP address
- netmask
- gateway
- DNS

## Telemetry

Two independent telemetry paths can be configured:

1. rail telemetry:
   - PMBus bridge / input power path
2. debug UART readback:
   - optional hardware mod path for live Vddr/Vcore/reset readback

Debug UART readback defaults to the original method being disabled, so the firmware remains usable on unmodified miners.

## Profiles

The public UI exposes bundled profiles directly from the admin page.

Public default visibility:

- `safe`
- `balanced`

Optional visibility:

- `experimental` behind the toggle

Applying a profile restarts the miner.

## Recovery

The supported recovery action is:

- `Restore Safe Profile + Restart`

This intentionally resets the miner to the bundled safe profile rather than using a dynamic known-good slot.

## Firmware Upload

Two firmware workflows are present in the UI:

1. upload external MCU firmware + manifest, then apply
2. generate MCU firmware on-device from entered DDR / Vddr / Vcore values

Current public support boundary:

- custom uploaded MCU firmware is not yet a supported path
- the supported tuning path is the on-device generator
- debug UART bridge instructions are still pending and are not documented here yet

The generator path is intended to reduce file juggling during tuning.

## Service Controls

The admin UI supports:

- start miner
- stop miner
- restart miner
- reboot system

## Support Bundle

The support bundle is the preferred field-diagnostics artifact.

It is intended to include:

- recent miner logs
- current config
- current state
- current stats
- telemetry snapshot
- stored miner history buffer

In a loader log, each `gpio-hints` value is a diagnostic sample. A value of
`0` or `1` reports the level read from Linux. A value of `-1` means the
sample was unavailable or invalid. Bus selection is separate. None of these
values proves that a board is present or that a power rail is active.

### Fan samples

`fan-samples.txt` reports the latest tachometer sampling window when the optional source-built helper is present. The standard release build still uses the existing helper. A missing record on that build is expected. The collector reads the saved window without starting a sampling loop or changing a fan setting.

- `fresh` includes a window number, age in whole seconds, sampling duration in milliseconds and one row per input. The window number starts over with each helper process.
- `missing` means there is no sample file. `stale` means the sample ended more than five whole seconds ago. `invalid` and `unavailable` mean the collector could not validate or read the record. Only fresh records include pin data.
- Each input has 1,000 sample slots. `low` and `high` count valid levels. `pairs` counts consecutive valid readings, including a valid previous reading at the window boundary. `rises` and `falls` count the observed transitions. A missed read breaks the pair. A sampled steady high or low line differs from an unreadable input. Zero rises alone does not identify a stopped fan.
- `unopened` counts slots without an open input. `seek_failed`, `read_failed` and `malformed` count failed positioning, missing bytes and unexpected bytes. A failed seek and a failed read can share a slot. Subtract low and high counts from 1,000 for the number of invalid slots. The setup flags add 1 for an export failure, 2 for a direction failure and 4 for an invalid initial reading.

These counts are diagnostic only. RPM reporting and existing alarms retain their original behavior, including the possibility that a failed read followed by a high sample registers as a rise in the legacy output. Do not infer safe cooling from the sample record.

For a separate engineering build, set `BUILD_FANTACH_FROM_SOURCE=1` in the release builder environment. This selects the repository source and installs a second entry point named `g1-fan-samples` for read-only reporting. The helper publishes a diagnostic window only with the default RPM output path. Before any deployment, check the resulting image size and sampling cadence on the intended board. The imported helper has a different build and has yet to be matched to this source.

Run `python3 tests/fan-samples.py` on Linux with a sanitizer-capable C compiler for a synthetic check. Set `ARM_CC` to the static ARM Linux compiler path with `qemu-arm` on PATH to compare Cortex-A7 output as well.
