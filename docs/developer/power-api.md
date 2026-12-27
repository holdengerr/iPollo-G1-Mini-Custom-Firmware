# Power API, version 1

`/cgi-bin/g1-power` on the miner. Fields may be added within version 1. Existing ones keep their name and meaning.

**Status:** confirmed over HTTP on the miner: GET 200, POST 401 without login, 200 with login, 400 for a bad action. `stop`, `start` and `restart` through the API have not been run on the miner.

## GET

No login, like `custom-miner-status`. Safe to poll every 2 s.

```json
{"api":1,"state":"STANDBY","busy":false,"startup":"mining",
 "detail":{"clocks_held":null,"g22_in_reset":true,"sensor_code":1236,"soc_c":41,"fan_fault":false,"fan_permille":0,"core_target_mv":860,"events":0,"note":"..."},
 "regulator_bus":{"transactions":310,"read_retries":0,"write_retries":0,"restore_retries":0,"line_repeats":0,"recovered":0,"failed":0},
 "guard":{"mode":"standby_owned","full_cooling":false,"last_stop":"","temperature_watched":false,"sensor_code":0,"soc_c":41,"tach":[0,0,0,0]}}
```

| `state` | Show as | Allowed action |
|---|---|---|
| `MINING` | Mining | stop, restart |
| `STOPPING`, `COMPUTE_INHIBITED`, `RAILS_REDUCED` | Stopping | wait |
| `COOLING_DOWN` | Stopped, cooling | start |
| `STANDBY` | Standby | start |
| `STARTING` | Starting | wait |
| `IDLE` | Stopped by something else | start, stop |
| `FAULT` | Fault, with `detail.note` | start (reloads the G22 and verifies the core first), stop |

- `busy` is true while a command runs. `startup` is what happens at power-on.
- `detail` holds the live fields only outside `MINING`. In `MINING` use `custom-miner-status`.
- `regulator_bus` counts since Linux started, or null before first use. `recovered` and `failed` are the outcomes of retried transactions.
- `guard` is null when the guard service is not running. Show that as a warning. `last_stop` is the reason if the guard stopped mining:
  `compute_without_miner`, `fan_failure`, `miner_hung`, `too_hot`.
- `guard.temperature_watched` is false in standby, and while mining with a G22 image the guard does not know. Then the miner must watch temperature itself.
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

## Other miners

`/etc/g1power.conf` can set `MINER_START`, `MINER_STOP` and `MINER_PROC` (a process name). The miner must own `/dev/ttyS1` while it runs,
release it within 15 s of a stop, and accept fans at 100 % and a held ASIC when it starts.
