#ifndef G1_LINUX_CUSTODY_H
#define G1_LINUX_CUSTODY_H
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

/* Zero initialize, supply the first four fields, one worker only.
 * The caller retains an immutable verified executable FD. Independently
 * pin /dev/ttyS1's filesystem and inode before authorizing the trial. */
struct g1_custody {
    int executable;
    uint64_t tty_fs, tty_ino;
    struct {
        void *ctx;
        /* Must verify independent, current console clearance, full process
         * visibility and continuous exclusion (including privileged actors).
         * Recheck the same evidence throughout operation via board.observe. */
        bool (*valid)(void *,pid_t,int);
    } external;
    /* Private state. No copies, concurrency or resets after a failure. */
    pid_t child;
    int fd;
    unsigned checks;
    bool failed;
};

/* guard_board.custody, via the board's context wrapper. Only after the
 * guardian has authenticated the current unreaped direct child. */
bool g1_custody_check(void *state,pid_t child,int uart_fd);
#endif
