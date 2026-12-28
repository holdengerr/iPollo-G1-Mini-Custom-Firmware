# Queue occupancy at work replacement

The MCU emits GL_LAUNCH after clearing obsolete results. Record its depth and compute retained unsent results from ordered enqueues minus first sends and unsent clears. Call depth_note after recovery reporting and immediately before life_report on each report in a single-session worker. Call depth_save only after stopping. No new UART traffic is needed.

The launch-depth.v1 header contains G1LD1, session, sample count and frozen flag. Each subsequent line contains job, journal sequence, turn, retained depth and retained unsent count. Fields are space-separated decimal numbers after the magic.

Pass the bytes, verified in-memory report with integer job keys and verified 15-field lifecycle rows to depth.reconcile. Replacement clears are counted separately. Same-turn ACK retirement can fall on either side of launch. A gap ends the known prefix. Missing or invalid supplemental observations never earn credit.

Run python -B check.py for reader examples. This is an offline component. Occupancy at launch cannot establish how long the queue was full, whether extraction stalled or whether another scheduler improves accepted work.
