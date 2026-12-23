# Counting watchdog restarts against a trial limit

A normal job consumes one ASIC RUN write. Each watchdog rescue consumes another. The direct experimental G22 build enforces a local cap of 20 writes including rescues and at most three rescues per generation. A host that counts only jobs could request work after the MCU has already exhausted its allowance. This experimental header lets the host withdraw new jobs earlier using existing observation frames.

## Inputs

Start with one zeroed `struct g1_runs` per uninterrupted session. Process complete validated reports in stream order. Any false return is terminal. Never reuse the state after an error. The caller checks packet integrity, session, sequence, bounds, frame order and STARTED confirmations. It supplies the number of distinct started jobs, numbered consecutively from one.

* Feed `g1_run_event` the generation and rescue ordinal from active-job observations only. A launch has count zero. A rescue must have result ID zero and ordinal one to three. READY, blocked, extraction, enqueue and full-cancellation copy events also identify the active job. A counter can advance across missing events. The bit mask records only explicitly observed rescue ordinals.
* Skip queued proof transmissions, expiry, clearing and ACK events. Their job field may identify a previous generation. Clearing can occur after a reset and before publication of the new launch.
* Feed `g1_run_snapshot` only a complete, coherent, uncensored, unsaturated snapshot. Check that launch count equals current job. Sum the 12 ordinary link counters and the full-cancellation copy counter in 64 bits. Subtracting this sum from the frozen event sequence leaves the cumulative rescue count because a terminal stop cannot publish another snapshot. This identity requires the paired event definitions.

## Scheduling

Before issuing or replacing work, add outstanding and confirmed jobs once each to `g1_min_rescues`. At 20, stop new work, freeze the existing cutoff or shorten it, and continue required monitoring, proof handling and stop processing. Reject an inconsistent total above 20. Keep the lower bound at drain entry separate from later observations.

The lower bound is the larger of the sum of generation maxima and the frozen total plus maxima for strictly later generations. The job active at the snapshot can overlap it. For example, a snapshot showing two rescues by job one and a count of one on job two imply at least three, even if only one explicit rescue was received. Delayed or missing observations can still hide a restart. Keep the MCU limit, timeouts and independent protection active. Neither the number of restarts nor an unchanged progress register measures downtime.

## Check

Run `cc -std=c11 -Wall -Wextra -Werror check.c -o /tmp/g1-budget && /tmp/g1-budget` in this directory. Controlled cases exercise overlapping observations, disjoint later generations and contradictions. No device access or mining result.
