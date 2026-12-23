
## Send a queued result before the first status byte

This direct G22 candidate leaves normal READY collection in place. Before a retaining refresh starts its status, if at least two slots are occupied and no occupied slot has completed a send, the existing result transmitter gets the opportunity first. Once an occupied slot has a completed send, the host can acknowledge it. Status may start without waiting for that acknowledgment when the original READY check allows it. An acknowledged slot can disappear before the next grant, so further sends remain possible. The original 1024-turn deadline still applies.

In a local run of the MCU foreground and native receiver, starting with three or four unsent results and filling to a fifth READY stopped the baseline before any result transmission. A threshold of three cleared those examples but failed when starting with two results and receiving three more. The threshold of two cleared all three scripted orderings. Each finished with two launches and five invalid-result acknowledgments. These are synthetic transport records with no eligible work. The threshold retains ordinary single-result launch priority. It is an experimental choice without a measured distribution of queue depths.

The test also reproduced a remaining stop with one queued result and four arrivals while status was partial. A full queue with asserted READY and no acknowledgment still stops. With READY low and four unsent slots, launch completed after one transmission without any acknowledgment. A previous send could also be acknowledged after the complete status. Clean replacement preserved four unsent clears. Sending a result first can cost 204 additional byte grants and may itself exhaust the launch deadline. There is no new mid-status wait for a free-slot capture, but the existing hardware behavior when all slots are full remains unverified.

The isolated RV32I link occupies 27812 application bytes, with a 480-byte audited peak stack and a 768-byte gap before the boot stack. Its clock provider remains unavailable. No physical commissioning, queue improvement or mining gain is established.

This is an experimental source overlay for the separately staged G22 mailbox application. It is not a standalone firmware build. Apply reserve(mcu_directory) only to a disposable source copy with the original arbitration logic and no other status reservation patch. The baseline application code SHA256 was d86d2b6ef5ca64a524023698d5d796ae306d8c0fdd8c0aa97491c18345d85d86. The experimental code SHA256 was 43b8aa504876f17616cb788431b88ccbc044b7106f69205c252a0793d3e25035 with GCC 14.2.0.

## Keeping first-send evidence through queue stalls

A retaining status can finish while the queue is full and READY remains asserted. The launch check and the normal foreground check each report an observation and a block in one turn. Export waits behind the unfinished launch. The earlier 32-row journal packs one pair per turn and can evict the first transmission before the acknowledgment that would free a slot.

In a hosted run with the direct G22 foreground and native receiver, 128 blocked turns generated 512 events. The previous journal consumed 129 rows and lost the first handoff. The candidate consumed two rows. With one extra pair before the stall it used three rows for 514 events instead of 129. In both cases the existing host trace reader consumed the complete stream through sequence 539 or 541 without a gap and checked each of the 512 callbacks against its sequence, job, turn, queue depth, event and empty result identifier. Both versions completed five synthetic handoffs, five invalid-result retirements and two launches.

The MCU stores up to 256 callbacks in a row. It distinguishes runs starting on the first or second poll. A change in turn pattern, job, depth, rescue count or intervening event ends a run. Earlier entries keep their original interpretation. These internal forms expand into ordinary events before transmission. The existing wire run encodes a different cadence and must not carry them.

This improves local retention only. Two events per 256-turn grant require roughly 65536 turns to drain 512 events even before competing traffic. An extended stall can still exceed the 106496-turn event lifetime or overflow the log. Censor gaps as before. Foreground turns are not milliseconds and repeated READY samples cannot count unique proofs. No production clock, physical execution or accepted-work gain is established.

Use trace_pressure.reserve(mcu_directory) on the original staged copy instead of calling overlay.reserve separately. It includes the neighboring scheduling overlay. The staged tree remains a separate dependency.
