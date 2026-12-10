/* Offline prototype: validate one exact CMD04 against 1..16 existing CMD00s.
 * Reuse the pinned production gate's frame parsing and Grin cycle predicate.
 * stdout on success: checked=N matches=0xMMMM (bit i is argv[i+2]).
 * Exit 2 on input or invocation error; a zero match mask is still success.
 * Run only inside bounded_batch_exec, not directly in a production host.
 */
#define main g1_single_gate_main
#include "proof_gate.c"
#undef main

int main(int argc, char **argv) {
    if (argc < 3 || argc > 18) {
        fputs("batch_gate=invocation\n", stderr);
        return 2;
    }
    uint8_t result[RESULT_SIZE], work[WORK_SIZE];
    if (load_exact(argv[1], result, sizeof result)) {
        fputs("batch_gate=result_input\n", stderr);
        return 2;
    }
    unsigned matches = 0;
    for (int i = 2; i < argc; ++i) {
        if (load_exact(argv[i], work, sizeof work)) {
            fputs("batch_gate=work_input\n", stderr);
            return 2;
        }
        if (frame_ok(result, sizeof result, 4) &&
            frame_ok(work, sizeof work, 0) &&
            g1_stage_d_cycle(work, result))
            matches |= 1u << (i - 2);
    }
    printf("checked=%d matches=0x%04x\n", argc - 2, matches);
    return 0;
}
