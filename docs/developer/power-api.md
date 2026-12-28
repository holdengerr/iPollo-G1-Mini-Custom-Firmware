# Power API, version 1

`/cgi-bin/g1-power` on the miner. Fields may be added within version 1. Existing ones keep their name and meaning.

**Status:** confirmed over HTTP on the miner: GET 200, POST 401 without login, 200 with login, 400 for a bad action, and `stop`, `start` and `restart` once each
(202, then standby, or mining with an accepted share). `release` and `owner` ran once each with a stand-in program that held `/dev/ttyS1` but never released
the ASIC clocks. No other miner has computed under this contract, so attend the first real handoff.

## GET

No login, like `custom-miner-status`. Safe to poll every 2 s.

```json
{"api":1,"state":"STANDBY","busy":false,"startup":"mining","owner":"original",
 "detail":{"clocks_held":null,"g22_in_reset":true,"sensor_code":1236,"soc_c":41,"fan_fault":false,"fan_permille":0,"core_target_mv":860,"events":0,"note":"..."},
 "regulator_bus":{"transactions":310,"read_retries":0,"write_retries":0,"restore_retries":0,"line_repeats":0,"recovered":0,"failed":0},
 "guard":{"mode":"standby_owned","full_cooling":false,"last_stop":"","temperature_watched":false,"temperature":"standby","sensor_code":0,"soc_c":41,"tach":[0,0,0,0]}}
```

| `state` | Show as | Allowed action |
|---|---|---|
| `MINING` | Mining | stop, restart |
| `STOPPING`, `COMPUTE_INHIBITED`, `RAILS_REDUCED` | Stopping | wait |
| `COOLING_DOWN` | Stopped, cooling | start |
| `STANDBY` | Standby | start |
| `STARTING` | Starting | wait |
| `RELEASED` | Handed to another program | stop, start |
| `IDLE` | Stopped by something else | start, stop |
| `FAULT` | Fault, with `detail.note` | start (reloads the G22 and verifies the core first), stop |

- `MINING` means the chosen miner's process is running. It does not prove the ASIC is computing.
- `owner` is `original`, or the name of the miner chosen with `g1power owner` until the next reboot.
- `busy` is true while a command runs. `startup` is what happens at power-on.
- `detail` holds the live fields only outside `MINING`. In `MINING` use `custom-miner-status`.
- `regulator_bus` counts since Linux started, or null before first use. `recovered` and `failed` are the outcomes of retried transactions.
- `guard` is null when the guard service is not running. Show that as a warning. `last_stop` is the reason if the guard stopped mining:
  `compute_without_miner`, `fan_failure`, `miner_hung`, `too_hot`.
- `guard.temperature` says why a temperature is or is not watched: `watched`, `standby`, `g22_not_running`, `other_owner`, `unknown_image`, `read_failed`.
  `temperature_watched` is true only for `watched`. With `other_owner` or `unknown_image` the miner must watch temperature itself.
- `sensor_code` is not degrees. `soc_c` is the Linux chip in degrees C, untrimmed, good to a few degrees.

## POST

Form body, same login cookie as `g1-admin`.

| Body | Reply |
|---|---|
| `action=stop`, `action=start`, `action=restart` | 202, then follow `state` with GET |
| `action=startup&value=mining` or `value=standby` | 200 |

Errors: 401 `login_required`, 409 `busy`, 400 `action` or `value`. All replies are JSON with `api` and `ok`.

The older `g1-admin` stop only ends the mining program. The guard notices the running ASIC and enters standby after about a minute.
During that minute `state` is `FAULT` with the note `nothing is supervising the ASIC`, and `guard.mode` is `compute_without_miner`.
Dashboards should use this API instead.

## Giving the ASIC to another miner

These are commands on the miner, not API actions. A web login cannot change who owns the hardware. The original mining service is never started by any of them.

| Command | Use |
|---|---|
| `g1power release` | From mining or standby. Ends in `RELEASED`: installed G22 image running, both ASIC clocks held and restart timers off (checked again last), core verified at 1060 mV, fans 100 %, `/dev/ttyS1` free, no miner started. For a program you start yourself |
| `g1power owner FILE` | Only in `STANDBY`. `start`, `stop`, `restart`, the API and the guard then use that miner until the next reboot. Nothing is written to flash |
| `g1power owner original` | Back to the installed miner. Only in `STANDBY`. A reboot does the same |

`FILE` has exactly these four lines:

```
OWNER=native
MINER_START="/usr/bin/g1-native launch"
MINER_STOP="/usr/bin/g1-native release"
MINER_PROC=g1-engine
```

To move a miner in for a test: `g1power stop`, wait for `STANDBY`, `g1power owner FILE`, `g1power start`. To go back: `g1power stop`, wait for `STANDBY`,
`g1power owner original`, `g1power start`. For good, put the same settings in `/etc/g1power.conf`, with `MINER_RC` naming the init script that `startup` enables or disables.

**The other miner must**

1. Keep `/dev/ttyS1` open from before it releases the ASIC clocks until they are held again. Otherwise the guard stops it after 60 s.
2. Take over the fans, which start at 100 %.
3. Watch G22 temperature itself if it loads its own G22 image. With another owner the guard never reads the sensor and reports `other_owner`.
4. Return from `MINER_START` within 60 s and from `MINER_STOP` within 20 s, and free `/dev/ttyS1` within 15 s after that. Then `g1power` kills
   the process named `MINER_PROC`. If the port is still held 5 s later the state is `FAULT`, with fans at 100 % and compute **not** confirmed stopped.
5. Either never create `/tmp/custom-miner-stats.json` or keep updating it. `g1power` deletes the last miner's copy on `release` and `start`. If the file exists and stops
   changing, the guard sets full fans after 180 s and stops the miner 420 s later (`miner_hung`). Without the file the guard does not watch for a hung miner.
6. Not start the installed service, and not touch the regulator without `/tmp/g1m-mcu-i2c.lock`.

A free port only lets `g1power` take over. Compute is confirmed stopped at `detail.clocks_held` true. In `RELEASED` with a program running, `g1power stop` cannot end that program: stop it first.
If Linux reboots during a test, the `startup` setting decides what runs. Use `g1power startup standby` first if the installed miner must not start by itself.
