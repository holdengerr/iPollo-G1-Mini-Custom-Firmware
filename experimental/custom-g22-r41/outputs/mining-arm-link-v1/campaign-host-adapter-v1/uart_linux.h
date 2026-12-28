#ifndef G1_UART_LINUX_H
#define G1_UART_LINUX_H
#include "reactor.h"
#include <sys/types.h>
#include <termios.h>

/* preflight(ctx, expected device, -1 before open or sole FD after open)
 * must independently check authorization and exclude other holders.
 * This is a single serialized owner. Do not copy this object or fork. */
typedef bool (*gu_custody)(void *, dev_t, int);
struct gu_uart {
    int fd;
    dev_t device;
    ino_t inode;
    dev_t fs;
    pid_t pid;
    struct termios saved;
    struct nr *reactor;
    uint32_t session;
    uint64_t last_empty;
    bool owned, configured, failed;
};
bool gu_clock_ms(uint64_t *);
bool gu_open(struct gu_uart *, dev_t, gu_custody, void *);
/* Use in the independent evidence callback, before handing out permission. */
bool gu_current(struct gu_uart *);
/* Startup transport only. Does not consume a frame or authorize any TX. */
int gu_idle(struct gu_uart *, uint64_t *observed_ms);
/* Use only after the supervised A4 exchange and pool login write.
 * The caller supplies the existing timeout fields. */
bool gu_attach(struct gu_uart *, struct nr *, struct scheduler *,
               int pool, struct nr_ops timeouts);
/* After independent stop. Does not drain or flush. Check result. */
bool gu_close(struct gu_uart *);
#endif
