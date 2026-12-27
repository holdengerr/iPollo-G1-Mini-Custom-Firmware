# Standby and regulator control

`g1power stop | start | restart | status` stops ASIC compute, enters low-power standby and resumes mining without a
Linux reboot. Everything runs on the miner. It needs the installed 1.2.1-test5 system and either known G22 application
(app code CRC `ffbefa6b` or `6028d0e0`), because the hold writes RAM addresses that belong to those builds. Physically
tested only with `ffbefa6b`.

| State in `/tmp/g1-power.json` | Meaning |
|---|---|
| `STOPPING`, `COMPUTE_INHIBITED` | Service stopped, fans 100 %, restart timers disarmed, both ASIC clocks held |
| `RAILS_REDUCED` | Core lowered from 1060 to 860 mV. No rail is switched off |
| `COOLING_DOWN` | Fans 100 % until the sensor code is at or below 1300 for 30 s |
| `STANDBY` | Fans at the lowest command, G22 held in reset |
| `STARTING`, `MINING` | G22 reloaded, core verified at 1060 mV, installed service started |
| `FAULT` | Something was not verified. Fans at 100 %, mining is not started |

A supervisor process restores the G22, the core voltage and 100 % fans if the standby process dies.

- `pmbus.c` reads and writes the regulator through the G22 port. It checks every ACK, both lines and the checksum.
- `g1ctl` has the single steps: `status`, `hold`, `monitor`, `regulator`, `core`, `core-up`, `fan`, `plan`, `standby`.
- `g1cycle N` repeats stop, standby, start and first accepted share.
- Build with `CC=<arm musl gcc> ./build.sh`. Paths default to `/tmp`; set `G1CTL` to use another location.

## Tested

20 consecutive cycles on one miner, each from live mining to standby (about 10 W at the wall) and back to a pool-accepted
share, without a Linux reboot. Two earlier runs stopped at cycles 4 and 13. Both defects are fixed here: a stop request mistaken
for a crash, and a latched regulator communication flag treated as a power fault. The write-and-verify bus repair has been
shown only by `test_pmbus.c`. Repeated line writes and voltage writes were not logged during the cycles, so it is unknown whether any occurred. `restart` has not been run on the miner.

## Limits

- STATUS_WORD bit 1 (communication error) is reported but does not block a start. It stays set until cleared, and this code
  does not clear it. Every other status bit is a fault.

- Not part of any release image and not started at boot. A reboot returns to normal mining.
- There is no temperature reading while the G22 is in reset.
- The core target never goes below 850 mV. The undervoltage trip is 800 mV and would latch the output off, and the
  regulator is reachable only through the G22. The trip setting is not changed.
- 0 % fan duty uses the driver's disable call. A duty value of 0 leaves the pin at whatever level it had.
  The fans still turn at about 1,350 RPM.
- Each start makes the installed service write its usual small state and log files to flash.
