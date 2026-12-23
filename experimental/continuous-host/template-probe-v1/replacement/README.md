# Which replacement revoked earlier work?

Capture the decision in the serialized scheduler after applying its eligibility rules, before returning SC_QUEUED. ID 3 identifies the single renewal request. Include replacement.inc after the probe definition, run hook.py's hook on the scheduler source, and call replacement_save after opportunity_save in post-stop export.

The optional replacement.v1 row contains G1R1 followed by session, connection, original assignment, new assignment, pool clean flag (0 absent, 1 false, 2 true), effective scheduler cutoff (0 or 1), total credit rows at the decision, prior accepts and open submissions for the original assignment on that connection. No extra pool or MCU requests. The final two counts exclude older assignments, unsent results and already rejected submissions.

The row boundary separates submissions written before the decision from later ones even when host timestamps tie. Match the first N submission rows in a verified credit export by their ledger assignment. For the original assignment, the final accepted count in that prefix minus prior accepts is the number credited later from already sent work. This difference must be between zero and the original open count. Keep later sends separate. Missing evidence is unknown. Check registration and observed STARTED independently before claiming new work ran.

## Local reactor results

| Pool flag | First submission at decision | Effective cutoff | Scripted credits after both jobs |
|---|---|---:|---:|
| True | Open | 1 | 2 |
| Absent | Open | 1 | 2 |
| False | Accepted | 0 | 2 |
| False | Open | 0 | 2 |

The local Linux reactor received a fragmented reply for a different job ID at the same height, using two archived proof fixtures. The host preserved attribution of an already written submission across revocation. These tests say nothing about how a real pool will answer, whether a new proof from revoked work would be paid, or how often replacement interrupts productive computation. The automatic trigger and physical timing are outside this test.
