# One deadline for both stop messages

An experimental Linux worker requests a trip, receives the first reply, closes its connections and then requests confirmation. Starting a fresh six seconds on that second request leaves cleanup outside the budget. In a controlled example the second exchange has a 5,902 ms upper bound. The bound from trip to guardian confirmation is 6,701 ms, with the reply recorded one millisecond later.

Use one boot and floor-millisecond CLOCK_MONOTONIC stamps. Record the origin immediately before the first STOP. Always retain the initial trip path and its separate 10 ms limit, even if timing fails. Before sending the second request use g1_stop_by(origin, now, &end) and send that absolute deadline. Poll only for the remaining interval. Require the receive and post-parse stamps to precede end. A difference of 5,999 ms permits a conservative 6,000 ms upper bound. Reject 6,000 ms.

The guardian records trip immediately before invoking the provider. After checking the second message identity and order, use g1_stop_accept(trip, now, end) before calling the confirmation provider. The guardian must receive and check that request less than 1,000 ms after its trip stamp. This catches late arrivals missed by checking only before polling. It cannot recover an earlier origin from an untrusted worker. Keep the provider deadline and recheck on both sides of sending the response. Never grant work in the terminal phase.

This header governs software completion only. A failed worker may never request confirmation. Record independently from before the earliest fault or stop, include detection time, measure sustained load reduction, and observe all fans and temperature through rundown. Acknowledgment does not prove a physical effect. No deployment, automatic restart or release changes.

Run `cc -std=c11 -Wall -Wextra -Werror check.c -o /tmp/g1-stop-check && /tmp/g1-stop-check` in this directory for arithmetic boundaries.
