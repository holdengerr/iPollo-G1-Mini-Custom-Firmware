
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

## Late ACK during a retaining refresh

A previously transmitted result can be acknowledged while STARTED is outstanding. The direct host output path prioritizes a queued result over the awaiting-start check. A partial input frame, pending persistence, rail service and transport drain can delay it. A full queue with no transmitted result has no corresponding valid ACK available.

In a hosted foreground test, the previous proof reached the receiver after issue of the retaining job and before its status. The baseline used a crossing proof buffered in transit. The pregrant version sent the proof after job issue. Both cases finished the eight-byte status with four occupied slots and another READY held. A scripted matching ACK released the first slot. The original 1024-turn lease stayed in effect.

| ACK processing opportunity | Outcome with 0 through 18 transmit bytes available on that turn |
|---|---|
| Two turns left | The old result retired and the second RUN occurred. With 64 byte grants on the next turn, all 19 cases completed STARTED. |
| One turn left | The old result retired and the second RUN occurred in every case. Only 18 available bytes completed STARTED. For 0 through 17 the next step stopped with STOP_TX and the host still knew only launch one. |
| At deadline | The foreground stopped before consuming the ACK. RUN count stayed at one. |

The status and STARTED transmission share the original job deadline. The pregrant policy improves access to a first transmission but does not reserve time for confirmation after ACK. Missing STARTED cannot distinguish an unlaunched job from a launch followed by incomplete transmission. Keep the job unconfirmed, preserve the last confirmed generation, and do not infer safe retry or power removal from that absence.

This exercise used a hosted MCU foreground, native receiver and injected invalid-result retirement ACK. It did not run the host reactor, verifier, ASIC or a pool. Byte grants and turns are controlled inputs. No occurrence rate or elapsed-time bound follows. A physical test would need the old result ID, ACK retirement, MCU launch and completed confirmation in order to distinguish the two cases.

## Guarded comparison

For the matched pair apply the same [ADC domain guard](../g22-adc-domain-v1/README.md) to both isolated mailbox builds. Apply this directory's overlay only to the second build. The 22 staged MCU files differ only in arbitrate.inc. The separate calibration input is identical. Do not combine this with a slot reservation change.

The grant now validates sensor0 before releasing transmission to an older result. A fresh sample still supplies status before the next launch. Otherwise a transient invalid display reading could disappear during transmission of the 204-byte result. The independent sensor1 checks remain in the foreground. The additional conversion and any delay to thermal publication have no physical timing bound in these builds.

| RV32I application | Bytes | Code SHA-256 |
|---|---:|---|
| Guarded control | 27812 | 4c70680d8da9d941f6433cda1f96f0aafd51428cafc71e829ac751a61f53e8c7 |
| Guarded result-first grant | 27900 | 0f222f7829c80b90c6429aaaa42679ebfcf8a9ac692e1c22f10a548354ee9e49 |

Both retain a 2560-byte session, 768-byte gap and 480-byte conditional stack bound. The clock remains unavailable. Hosted invalid-code injection stopped the second launch at both boundaries. The hosted sensor is a stub. No ADC latency, physical stop, proof gain or deployment is established. One initial queued result plus four arrivals during partial status still reaches the job deadline.

## Matched pressure logging

The journal now accepts the sensor-checked arbitration revision. For a comparison with identical logging, apply trace_pressure.journal to the control and trace_pressure.reserve to the experimental build. Start each with a separate clean staged source tree and the same ADC domain guard. Do not apply overlay.reserve as an additional step.

The paired RV32I builds retained the same stack and session bounds. With logging the control was 28112 bytes (SHA-256 0bf99b75cd4d5a3324dd02165f740496ee8a63b33c3ad993a40983b1edb37446) and the result-first application was 28200 bytes (78b12eaf72e1c89047bc09c5559e9ea6b6c13dda84959d0d14ae6ca64cffc6cc). The clock remains unavailable. The separate hosted check held scheduling fixed and varied only journal packing. It retained the first-send evidence across 512 and 514 scripted callbacks. These checks do not establish physical timing or sustained throughput.
