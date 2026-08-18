# Qualification Matrix

Use this file to record each release candidate before public distribution.

| Candidate | Profile | Telemetry | Boot | Restart | 8h run | Overnight | Shares/min | Duplicate rate | Result |
|---|---|---:|---|---|---|---|---:|---:|---|
| `1.2.1-test5` | custom `2100/1480/1060` | on | pass | pass | pass (8.4h) | not run | 2.05 latest | 23.7% result-frame repeats | pass |
| pending | `stable-1872-v1080` | off/optional | pending | pending | pending | pending | pending | pending | pending |
| pending | `perf-1992-vddr1200-vcore1080` | optional | pending | pending | pending | pending | pending | pending | pending |

## Minimum pass criteria

- No false fault LED during a healthy run.
- No boot loop on three consecutive bad starts; safe recovery must engage.
- No malformed firmware upload may replace the active running artifact.
- Dashboard and admin page must render sane values when telemetry is unavailable or stale.
