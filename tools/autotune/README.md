# Offline tuning engine

Compares recorded operating points and says hold, confirm or promote. It has **no device access** and cannot apply a setting. Python standard library only.

```
python tuner.py report operating_points.json
python tuner.py decide operating_points.json efficiency
python tuner.py decide operating_points.json power_budget --budget 95
python tuner.py plan
python import_sessions.py EXPERIMENT.json results.json
python tuner.py decide results.json efficiency --look 1 --looks 2
python replay.py
python validate.py
python test_tuner.py
python test_import.py
```

| File | Purpose |
|---|---|
| `tuner.py` | Measures, limits, decisions, test-time planner |
| `operating_points.json` | 52 archived windows, June to December 2026, each with a source hash |
| `build_dataset.py`, `july_unique.csv` | Rebuild that file from the private archive |
| `import_sessions.py` | Turns native ARM session folders into windows |
| `validate.py`, `validate.txt` | How often the engine is wrong, and the last result |
| `replay.py` | Runs the archive through the engine |

## Measures

| Measure | Definition |
|---|---|
| Raw graph rate | Change in `0x41000040` ÷ observed seconds. Includes time lost to resets |
| Effective graph rate | 42 × unique valid proofs ÷ seconds |
| Yield | Effective ÷ raw |
| Speed between resets | (Graphs + 2.01 × resets) ÷ seconds. Shows whether a clock drives the search |
| Delivery | Accepted shares ÷ verified proofs |
| Graph efficiency | Graphs per Wh of wall energy. Decides between settings |
| Credit per hour | Accepted **difficulty** ÷ hours. A share count only at difficulty 1 |
| Accepted mining efficiency (credit per kWh) | Accepted difficulty ÷ whole-machine wall energy over the same window |
| Utilization | Graphs ÷ (graphs + 2.01 × resets) |
| Coverage | Part of the window with usable counter readings |

**The factory 0.85.** Factory cgminer and the older host show raw graphs × 0.85. Divide by 0.85 once to get the raw rate back. Never apply it to counter readings, or to a rate computed from shares, which already includes every loss. It is a display constant, not a measured efficiency.

## How it decides

1. **Graphs pick the winner, shares do not.** Shares are too few to rank settings.
2. A candidate must beat the installed profile with 95 % confidence, corrected for the number of candidates.
3. Limits come first: 2100 MHz DDR, second clock 315, 1480 mV Vddr, 1060 mV Vcore, 2.5 resets a minute, and the factory temperature stop. A profile over a limit is never recommended. Changing `LIMITS` needs its own review.
4. **Confirm** means better on graphs or energy, but something is still missing. **Promote** also needs two matched test blocks, live protection evidence, and a yield that is not more than 5 % worse.
5. Lower yield is a veto.
6. Missing energy stays missing. Such a profile cannot be ranked for efficiency, balance, low power or a power budget.

| Objective | Goal |
|---|---|
| `performance` | Most graphs |
| `efficiency` | Most graphs per Wh |
| `balanced` | Equal weight on both |
| `low_power` | Least power while keeping 90 % of installed speed (`--floor`) |
| `power_budget` | Most graphs under `--budget` watts |

## How often it is wrong

`replay.py` counted 5 to 8 % false gains against a 5 % target. **That spread was mostly luck.** It used one way of cutting the July runs into 63 pairs, and a true 5 % gives anything from 1.6 to 8.7 % on that few. Over every starting minute the rate is 5.4 % for 5 and 10 minute blocks, and 5 % is within the uncertainty.

| Cause checked | False gains | What the engine does |
|---|---:|---|
| Neighbouring minutes related to each other | None found | Nothing needed |
| Checking after each of 4 groups | 12 % | Planned looks: 5 % |
| Best of 4 candidates | 15 % | Corrects for the number tested: 5 % |
| Judging a setting on the history that suggested it | 18 % | Promotes only on new matched blocks: 5 % |
| Drift of 1 % an hour, order A A B B | 90 % | Needs a balanced order. A B B A: 6 % |

Resets explain nearly all the noise in the graph rate. They arrive at random and each costs about two graphs. The error now comes from the reset count, so a setting that resets more gets a wider one.

**Planned looks.** Fix the number of looks before the test and give it as `--looks`. Early looks need stronger evidence. The engine says `stop` when a 1 % gain is ruled out. With up to 4 groups of four 30 minute blocks:

| True change | Called better | Mean mining |
|---:|---:|---:|
| 0 % | 2 % | 2.7 h |
| +1 % | 91 % | 4.0 h |
| +2 % | 100 % | 2.3 h |

If blocks of one test disagree more than chance allows, the error grows to match. Choose the objective before the run too. Trying all five and keeping the best is another way to be fooled.

## Test time per setting

One-sided 95 % confidence, 80 % chance of finding a real gain:

| Gain | Graph counter | Graphs and wall energy | Accepted shares |
|---:|---:|---:|---:|
| 1 % | 1.5 h | 1.7 h | 994 h |
| 2 % | 22 min | 25 min | 250 h |
| 5 % | 10 min* | 10 min* | 41 h |
| 10 % | 10 min* | 10 min* | 10 h |

\* The formula gives less. Use 10 minutes as a floor, because the 120 s window and warm-up need time to settle.

Run at least two blocks in the order A B B A. The noise figures come from one July campaign and December energy windows. They do not cover slow drift between days. Confirming that yield is not 5 % worse takes about 37 hours per setting, so do it only for a winner.

## Importing sessions

`EXPERIMENT.json` lists the session folders with block number and profile, plus settling time and window length. Nothing in the logs is edited by hand. `--check DIR` prints one session.

- Files used: `graphs`, `recoveries`, `observations`, `clocks`, `status.txt`, `power.csv`, `faults`, `tuned-*.json` and `.events`.
- A proof counts in the window in which it arrived, and its accepted share goes with it.
- Energy is the meter's own total between its first and last change inside the window. The power samples are only a cross-check.
- Missing files give null. Damaged, cut-off or mixed-up files raise an error.
- Without a `clocks` file, `profile_verified` stays null and the engine cannot promote.

Tested on R9 to R36 sessions and on synthetic four-block runs. The `r39` build first ran on December 28 (session R44C). This importer's tests do not include that recording. The receipt and ledger audit is a separate check, still done by `analyze.py`.

## Telemetry contract

One record per window. Use `null` for anything not measured, never zero.

| Field | Meaning |
|---|---|
| `name`, `source` | Run identity, and file with hash |
| `profile` | `ddr_mhz`, `second`, `vddr_mv`, `vcore_mv`. Voltages are configured targets |
| `start` | Window start on the miner's uptime clock. Shows the test order |
| `block` | Same value for the settings tested together in one A B B A group |
| `seconds`, `coverage` | Window length, and the usable part of it |
| `graphs`, `graphs_source` | Counter change, and `counter`, `display_average` or `display_samples` |
| `resets` | Watchdog resets |
| `unique_valid` | Locally verified, distinct proofs |
| `accepted`, `accepted_difficulty` | Accepted shares, and their summed difficulty |
| `energy_wh`, `energy_seconds` | Wall meter total change, and its own duration |
| `max_sensor_code` | Highest raw sensor reading, as the decimal digits shown |
| `protections_ok` | True only if fan, temperature, rail and control checks held for the whole window |
| `profile_verified` | True only if clock readbacks matched before, during and after |

Proposed Prometheus names. Counters are totals, so rates come from the server:

| Metric | Type |
|---|---|
| `g1_graphs_total` | counter |
| `g1_watchdog_resets_total{step}` | counter |
| `g1_proofs_valid_total` | counter |
| `g1_submissions_total{result}` | counter |
| `g1_accepted_difficulty_total` | counter |
| `g1_profile_info{ddr_mhz,second,vddr_mv,vcore_mv}` | gauge, always 1 |
| `g1_telemetry_gap_seconds_total` | counter |
| `g1_sensor_code`, `g1_fan_rpm{fan}` | gauge |
| `g1_wall_energy_wh_total` | counter, from the meter exporter, never required for mining |

**Dashboard.** Show three rates side by side: raw, effective and credited (accepted difficulty × 42 ÷ seconds). Show ± on the last two. At 30 minutes they swing by about 13 % from luck alone.

**Tuning interface.** The runtime writes windows. The engine reads them and returns `decide --json`: `action`, `profile`, `gain`, `gain_low`, `needs`. Applying a profile stays with the operator, and with that component's own checks. The engine must not run on the miner's safety path.
