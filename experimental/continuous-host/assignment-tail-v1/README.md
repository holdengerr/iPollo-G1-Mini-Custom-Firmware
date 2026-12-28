# Assignment expiry listening window

Optional source patch for the tagged direct worker. Apply with git apply listen.patch from a disposable directory containing tagged_worker.c. The patch requires that existing worker and its paired host build.

Reason 2 is assignment expiry. Reuse the final job service rule while the host would otherwise observe quiet. With a 1,800 ms lead, 800 ms reply budget and 300 ms stop reserve, this keeps polling for at most 700 additional milliseconds. Reason 1 (outer limit) and reason 3 (job cap) are unchanged. Outstanding work already prevents a quiet exit.

The cutoff stays frozen. Replacement launches and refresh stay disabled. A newly observed result still needs attribution, eligibility, ACK and pool processing. If service takes too long the trial may fail. No guarantee of sufficient time for a new result.

Offline boundary checks cover ages 28,200, 28,899, 28,900 and 30,001 ms with a 30 s assignment. Compare first frame time, credit, normal stop and wall energy against the original under matched physical conditions before selecting a default. No physical gain established.
