# Guardian wait during worker silence

Apply poll_window.clamp to a disposable copy of the direct guardian after the active tach and STOP confirmation changes. The integration check requires a byte match to the previous guardian object before substituting the new one. The original parent and firmware images remain unchanged.

The guardian monitors requests from the Linux worker independently of whether a pool job is available. The previous monitor checked its current lease and then requested a fixed four-millisecond wait. With only one millisecond left, that requested three milliseconds beyond the remaining integer budget. The following health check already refused to renew expired authority.

The change caps each untripped wait at the smallest of four milliseconds, remaining lease, remaining board deadline and remaining worker input allowance. Existing expiry checks run first. The worker input allowance is 1000 ms in NEW, 4000 ms in PRIME and 20 ms otherwise. These are ceilings. A request deadline, thermal observation, acquisition floor for fan speed or other operation can shorten the current lease. Active fan freshness remains strictly below four seconds. Once tripped, the separate STOP exchange retains the original poll and confirmation checks.

The isolated ARM monitor check covers remaining times 0 through 5 ms for each active phase and each of the three limits. At zero the monitor rejects before polling. With a simulated worker silent until expiry and an idealized wake at the requested duration, the subsequent test call to trip records the following relative times.

| Remaining lease in ms | Earlier guardian | Revised guardian |
|---:|---:|---:|
| 1 | 4 | 1 |
| 2 | 4 | 2 |
| 3 | 4 | 3 |
| 4 | 4 | 4 |

These are simulated integer timestamps. Scheduler delays, clock quantization, callback latency and actuator response remain unmeasured. No software poll guarantees a physical deadline.

Worker silence and MCU silence differ. If the worker continues calling the guardian, the input deadline alone cannot detect missing MCU progress. The selected host thermal channel checks the time since its acquisition floor, separately from the parent observations. A failed Linux host cannot execute either software check. The board provider must still enforce expiry independently and preserve cooling. A successful trip callback is insufficient evidence of physical load removal.
