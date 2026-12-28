# Standby and regulator control

`g1power stop | start | restart | release | owner | status` stops ASIC compute, enters low-power standby and resumes mining without a
Linux reboot. A guard service supervises mining, and `/cgi-bin/g1-power` offers the same commands to a web page
([API](../../docs/developer/power-api.md)). Everything runs on the miner. It needs the installed 1.2.1-test5 system and either known G22 application
(app code CRC `ffbefa6b` or `6028d0e0`), because the hold writes RAM addresses that belong to those builds. Physically
tested only with `ffbefa6b`.

| State in `/tmp/g1-power.json` | Meaning |
|---|---|
| `STOPPING`, `COMPUTE_INHIBITED` | Service stopped, fans 100 %, restart timers disarmed, both ASIC clocks held |
| `RAILS_REDUCED` | Core lowered from 1060 to 860 mV. No rail is switched off |
| `COOLING_DOWN` | Fans 100 % until the sensor code is at or below 1300 for 30 s |
| `STANDBY` | Fans at the lowest command, G22 held in reset |
| `STARTING`, `MINING` | G22 reloaded, core verified at 1060 mV, installed service started |
| `RELEASED` | Both clocks held, core verified at 1060 mV, fans 100 %, no miner started. For [another miner](../../docs/developer/power-api.md#giving-the-asic-to-another-miner) |
| `FAULT` | Something was not verified. Fans at 100 %, mining is not started |

A supervisor process restores the G22, the core voltage and 100 % fans if the standby process dies.

- `pmbus.c` reads and writes the regulator through the G22 port. It checks every ACK, both lines and the checksum.
- `g1ctl` has the single steps: `status`, `hold`, `monitor`, `regulator`, `core`, `core-up`, `fan`, `plan`, `standby`.
- `g1cycle N` repeats stop, standby, start and first accepted share.
- `g1ctl guard` runs as a service. It raises the fans and asks for a stop if compute runs without a miner, a fan or its reader fails,
  the miner hangs, or the G22 sensor code nears its trip. It never lowers cooling or starts mining.
- Regulator retries, partial failures and recoveries are logged as they happen and counted in `/tmp/g1-bus.json`.

## Build and install

`CC=<arm musl gcc> ./build.sh`, then `package/make.sh`. Copy `g1power.tar` to the miner, unpack it and run `sh install.sh install`.
It adds five files and changes none. `sh install.sh remove` undoes it. `g1power startup standby` makes the miner power on into standby.
`test_g1power.sh` runs the control flow and the API with stand-ins on a Linux computer.

## Tested

100 of 100 consecutive cycles on one miner with the installed package, each from live mining to standby (about 10 W at the wall) and back to a pool-accepted
share, without a Linux reboot. Stop to standby took 54 to 78 s and start to first accepted share 48 to 198 s (median 68 s). 10,201 regulator
transactions needed no retry, so the retry code was not exercised. An earlier version completed 20 cycles. Two runs before that stopped at cycles 4 and 13. Both defects are fixed here: a stop request mistaken
for a crash, and a latched regulator communication flag treated as a power fault. The write-and-verify bus repair has been
shown only by `test_pmbus.c`. 

45 minutes of standby with the G22 in reset: 9.98 W on average (9.9 to 10.5 W), fans 1,325 to 1,425 RPM, Linux chip at most 27 °C, no fan
fault, then an accepted share 80 s after the start command.

After an ordinary reboot from mining, the guard and mining came back unaided and the first share was accepted 78 s after boot (one run).
With `startup standby`, a reboot led to standby 81 s after boot without starting the miner (one run). A 12 V power-on has not been tried in either setting.

With the installed package: `restart` once, 48 s to an accepted share. With the mining service stopped on purpose, the guard
held the ASIC about 65 s later and reached standby unaided.

`stop`, `start` and `restart` through the web API passed once each. `release` handed over a held ASIC with no miner started, a stand-in kept the UART for
80 s without the guard stepping in, and `g1power` took the ASIC back. A stand-in chosen with `owner` was started and stopped the same way. The original miner
was absent at every check and then mined again. The stand-in never released the clocks, so another miner that computes, and the guard acting on one, are untested.
With another owner the guard does not watch ASIC temperature.

The fan, hung-miner and temperature stops have not been provoked on the miner.

## Limits

- STATUS_WORD bit 1 (communication error) is reported but does not block a start. It stays set until cleared, and this code
  does not clear it. Every other status bit is a fault.

- Not part of any release image.
- While the G22 is in reset the only temperature is the Linux chip's own sensor. Above 75 °C the fans go to 100 %.
- The core target never goes below 850 mV. The undervoltage trip is 800 mV and would latch the output off, and the
  regulator is reachable only through the G22. The trip setting is not changed.
- 0 % fan duty uses the driver's disable call. A duty value of 0 leaves the pin at whatever level it had.
  The fans still turn at about 1,350 RPM.
- Each start makes the installed service write its usual small state and log files to flash.
