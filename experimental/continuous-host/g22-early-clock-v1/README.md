# Refuse an unbound clock provider before peripheral setup

The earlier [guarded pair](../g22-rescue-latch-v1/guarded-builds.md) could reach rail setup and ASIC initialization before the foreground clock check. Apply reject_unbound to disposable copies of boot_main.c and clock_unbound.c together. This adds a separate, side-effect-free availability predicate, leaving the live clock checks in place. The current provider always returns false.

On valid application entry the linked boot stub masks interrupts and sets the stack and trap vector. The 64-byte full_boot_main frame saves registers, calls the provider predicate and branches on zero directly to register restore and return. The caller parks. Both RV32I links were checked instruction by instruction along that path. It performs no peripheral initialization. Invalid loader and trap paths retain their separate fault handling.

| GCC 14.2.0 link | Bytes | SHA-256 |
|---|---:|---|
| Guarded control | 28540 | 173ed78fa7fd33cea5bda6c406481ded93be12456fa44dfb41aafc065c9b5f6c |
| Late latch check | 28632 | cfdc41d921a0cfe39851461009f8df4abad17f679223c3f8a91b62b03e23090f |

Both retain the original foreground check, timer ownership audit, ADC guard and mailbox order. These are offline links. Neither can mine or measure a timer. Loading a parked application could interrupt existing supervision. The early return does not stop pre-existing ASIC load, guarantee cooling or establish recovery. Do not deploy these images.
