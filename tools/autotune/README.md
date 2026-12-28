# Offline tuning engine

Compares recorded operating points and says hold, confirm or promote. It has **no device access** and cannot apply a setting. Python standard library only.

```
python tuner.py report operating_points.json
python tuner.py decide operating_points.json efficiency
python tuner.py decide operating_points.json power_budget --budget 95
python tuner.py plan
python replay.py
python test_tuner.py
```

| File | Purpose |
|---|---|
| `tuner.py` | Measures, limits, decisions, test-time planner |
| `operating_points.json` | 52 archived windows, June to December 2026, each with a source hash |
| `build_dataset.py`, `july_unique.csv` | Rebuild that file from the private archive |
| `replay.py` | Runs the archive through the engine |

## Measures

| Measure | Definition |
|---|---|
| Raw graph rate | Change in `0x41000040` ÷ observed seconds. Includes time lost to resets |
| Effective graph rate | 42 × unique valid proofs ÷ seconds |
| Yield | Effective ÷ raw |
| Credit per hour | Accepted **difficulty** ÷ hours. A share count only at difficulty 1 |
| Credit per kWh | Accepted difficulty ÷ whole-machine wall energy over the same window |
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

## Telemetry contract

One record per window. Use `null` for anything not measured, never zero.

| Field | Meaning |
|---|---|
| `name`, `source` | Run identity, and file with hash |
| `profile` | `ddr_mhz`, `second`, `vddr_mv`, `vcore_mv`. Voltages are configured targets |
| `block` | Same value for the settings tested together in one A B B A group |
| `seconds`, `coverage` | Window length, and the usable part of it |
| `graphs`, `graphs_source` | Counter change, and `counter`, `display_average` or `display_samples` |
| `resets` | Watchdog resets |
| `unique_valid` | Locally verified, distinct proofs |
| `accepted_difficulty` | Sum of accepted difficulty |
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
