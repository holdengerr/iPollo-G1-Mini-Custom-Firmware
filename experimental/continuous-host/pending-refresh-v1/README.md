# Pending refresh admission

This is a source overlay for the experimental direct host. It requires the staged admission translation unit with SHA256 3234ff475bc13f013d7f3c772b9feeda62cd95616ba69df812940d640fd273da. The full staged tree and archived proof fixture are separate dependencies. This directory alone cannot build a worker.

Call `overlay.apply(source)` on a disposable copy of the staged UTF-8 source after checking its digest. Use the returned source for both preview and final admission. Keep the original issued and started counters, deadline checks, ledger and submission rechecks.

The host may have issued a refresh while the MCU still owes a result for the previous confirmed job. The two work records can verify the same proof. Treating the pending copy as an unrelated assignment would reject that result. Waiting for its start could delay an acknowledgment required to drain the old queue.

The helper applies only after the confirmed job passes currentness and proof verification and another record matches. It permits that second match only on the immediately pending refresh with identical assignment metadata, header and lane. It never credits the pending job. A third conflicting match still rejects the result.

An ARM replay reproduced the old object exactly and evaluated one archived proof in two pending refresh orderings, with and without a changed seed byte. The original rejected both. The replacement emitted one local submission for the original job in each case. Stale, conflicting, duplicate and revoked work remained suppressed. This establishes a host decision change only. The physical frequency of this ordering and any effect on accepted work remain unknown.
