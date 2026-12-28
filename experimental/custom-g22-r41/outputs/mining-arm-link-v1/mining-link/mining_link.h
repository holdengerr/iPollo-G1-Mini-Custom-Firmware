#ifndef MINING_LINK_H
#define MINING_LINK_H
#include "linked.h"

/* Single cold mining attempt. Inherited by exactly one direct child.
 * Parent supplies independently verified UART identity and live callbacks.
 * The owner services the existing protection loop between nonblocking turns. */
struct mining_link {
    struct worker_link link;
    struct linux_providers native;
    struct linux_io io;
    struct uart_guard guard;
    struct bridge_pin tty;
    int offer;
    uint64_t limit;
    bool prepared, child, ready, attempted, failed;
};
bool mining_prepare(struct mining_link *,struct linked_parent *);
bool mining_child(struct mining_link *,struct device *);
enum link_result mining_arm(struct mining_link *,struct device *,int,uint64_t);
#endif
