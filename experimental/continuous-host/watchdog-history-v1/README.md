# Watchdog history across proof extraction

The direct G22 foreground retains both the partial READY-low poll count and the equal progress sample count when extracting a result. Staging new work resets both. For this build a rescue requires six equal checks spaced by P = 131072 watchdog-advancing low polls. Do not apply this analysis to accelerated test builds, different sampling schedules or preloaded counters.

Call history(report, rows) after validating the 15-field result rows and continuity. Use adjacent extractions in the same capture job even when the independent origin is older. If the rescue epoch increased by r in D turns, at least max(0, 6Pr − D) low polls must have contributed before the first extraction. Integer division by P bounds the number of preceding equal checks from below. One foreground step advances the counter at most once. The first extraction can precede a low poll when replacement stalls. The second occurs before the poll or on a high poll. A progress change can discard accumulated history. It cannot accelerate the next rescue.

A null result means incomplete observation. An empty list means no observed within-job transition between adjacent extractions. Neither excludes a rescue after the last extraction. A positive bound establishes retained history, never unnecessary recovery, ASIC idle time or lost work. For a protected direct trial compare this evidence with verified proof origins, retirement and credited work before changing the watchdog. No watchdog changes here.

Run python -B watchdog_check.py for arithmetic boundaries.

Call opportunities(report) after the launch and continuity checks. Each closed launch interval permits at most one watchdog-advancing low poll per turn, capped at three recoveries. A stalled pre-replacement status may allow a low poll in the same turn as a capture. Keep those turns in the upper bound. A zero maximum excludes recovery for that interval. A positive maximum cannot establish recovery. Run python -B window_check.py for boundaries.
