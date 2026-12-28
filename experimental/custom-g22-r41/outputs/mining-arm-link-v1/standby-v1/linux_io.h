#ifndef G1_LINUX_IO_H
#define G1_LINUX_IO_H
#include "device.h"
#include "uart_guard.h"

/* One stable caller-owned instance per acquisition. No defaults.
 * claim returns a distinct, already supervised bridge lease without reset.
 * valid includes independent continuous exclusion and same-boot evidence.
 * custody forwards the three gu_open checks to a separate supervisor. */
struct linux_providers {
    void *ctx;
    dev_t tty;
    struct uart_guard *guard;
    const struct owner *owner;
    bool (*claim)(void *,uint64_t,uint32_t,int *);
    bool (*valid)(void *,int,uint64_t,uint32_t);
    bool (*recover)(void *,const struct loader_tx *,const struct stop_ticket *,uint64_t *);
    bool (*drop)(void *,int *);
    /* Nonzero pin selects the native adapter. No injected claim/drop then. */
    struct bridge_pin bridge;
};
struct linux_io {
    struct linux_providers p;
    struct gu_uart *uart;
    pid_t pid;
    int bus,fd,lock;
    uint64_t lock_fs,lock_ino;
    unsigned checks;
    uint32_t session;
    uint64_t generation;
    bool failed,closed;
};
/* Pre-fork only. Require an empty destination. No hardware transactions. */
bool linux_bridge_prepare(struct bridge_pin *);
bool linux_io_bind(struct device_io *,struct linux_io *,const struct linux_providers *);
#endif
