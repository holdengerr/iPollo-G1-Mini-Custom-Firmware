# Late-proof host with 40-second dwell

This source-only candidate copies `custom_mcu_host_async_sustained_lane1_v7_lateproof_v1.lua` and changes only the fallback `G1_MIN_NO_PROOF_DWELL_SECONDS` value from 20 to 40. An explicit environment value overrides the fallback, so a physical comparison must record an effective value of 40. The v7 MCU, ASIC setup, pool protocol, proof gate and ACK/ARM behavior are unchanged by this host edit.

The local QEMU ARM Lua, PTY and fake-pool replay `outputs/custom-pipeline-overnight/host/replay_async_host_v7_lateproof_dwell40.py` passed: a changed-job dispatch gap of at least 40 seconds with the variable unset, a uniquely validated eligible earlier-work proof and synthetic acceptance, stale-height quarantine, and duplicate suppression. The fake pool result is modeled evidence, not physical pool acceptance. The candidate has not run on the miner.
