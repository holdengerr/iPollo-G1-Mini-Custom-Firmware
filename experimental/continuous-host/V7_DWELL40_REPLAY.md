# V7 lane-one 40-second dwell contingency

The source diff from `custom_mcu_host_async_sustained_lane1_v7_v1.lua` is one fallback constant: `G1_MIN_NO_PROOF_DWELL_SECONDS` 20 → 40. The same 600-second/64-work limits, v7 rescued-marker wait classification, exact ARM-only dispatch permit, lane-one seed, native proof gate, UART ACK, Stratum identity/submission/response and health handling remain. The default no-proof refresh is 60 seconds, later than this dwell.

A saved focused v7 witness showed rescued state near active-generation age 20.5 seconds. A 40-second dwell tests whether work after rescue needs more time to yield a result; it does not establish that rescue improves yield. This 40-second candidate has **not** run on physical hardware. Do not alter an active 20-second package mid-run.

The local research replay used QEMU ARM Lua, a PTY mock MCU and fake Stratum pool. It passed four changed jobs with a uniquely valid exact-work proof; a CMD05 followed by legacy and extended rescued ACK_PENDING markers, then ARM2 as the sole next-work permit; and two changed jobs with the dwell variable unset, a dispatch gap of at least 40 seconds, and a uniquely valid proof/ACK/synthetic pool response. Its saved valid lane-one proof fixture is not included in this source repository. Synthetic pool acceptance is not physical miner evidence.

A future wrapper must explicitly set the effective environment value to 40 or leave it unset and record that choice. Compare only after the current 20-second baseline is archived, with the same v7 MCU image, electrical and cooling profile, pool difficulty mix, and score window. Use accepted difficulty per full elapsed time, rejects/stales and recovery overhead to judge the result.
