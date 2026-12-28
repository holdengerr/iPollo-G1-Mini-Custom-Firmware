# Indexed segmented submission journal (offline source)

This versioned source package implements a finite native submission journal for the independent host miner. It preserves global submit IDs, exact proof-signature deduplication, pending-delivery holds and hash-linked record bytes across four segments. Each segment is capped at 4,096 records and 1 MiB; the entire journal stops at 16,384 records. The in-memory AVL index accelerates full-signature and epoch lookups while every invocation still verifies and replays the complete chain.

The package is an **offline development artifact**. It is not the active miner journal or a deployment instruction. The production host requires an exact binary SHA pin, and the saved target overlay has insufficient demonstrated space for a full four-segment journal plus host binaries. Target JFFS2 durability, current free space, crash recovery, unknown pool-delivery reconciliation and exclusive UART ownership remain unqualified. A finite journal must stop at its cap; rotating to a fresh identity root would discard duplicate history.

## Reproduce the focused checks

From WSL or another Linux environment with GCC and Python 3:

```sh
python3 -B test_segmented.py
gcc -std=c11 -O2 -Wall -Wextra -Werror test_avl.c sha256.c -o /tmp/g1m-ledger-avl-test
/tmp/g1m-ledger-avl-test
sha256sum -c SOURCE_SHA256SUMS
```

The tests compile into temporary paths and exercise rollover, global IDs and signatures, pending holds, malformed/torn roots, and AVL rotations. The source and tests were copied from the separately reviewed `host-epoch-segmented-index-v2` coordination artifact. The full host pairing and 4,096/16,384 boundary exercises remain in the private coordination workspace pending target admission. This public package makes no target timing or mining-gain claim.
