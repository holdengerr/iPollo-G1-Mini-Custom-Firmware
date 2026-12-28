#ifndef G1_CONNECTION_H
#define G1_CONNECTION_H
#include "pool_settings.h"
#include <pthread.h>
#include <stdatomic.h>

/* Owner thread serializes calls. Zero-initialize once, never move. Keep the
 * bound settings alive until collect has reaped the worker, even after Stop. */
struct connection {
    pthread_t thread;
    struct pool_settings settings;
    uint64_t epoch,transition,by;
    int result;
    bool running;
    atomic_bool canceled;
};
enum progress { WAITING, FAILED_REAP_PENDING, FAILED_LOGIN, CONNECTED, DISCARDED };
bool connection_begin(struct connection *,const struct pool_settings *,
                      uint64_t epoch,uint64_t transition,uint64_t by);
void connection_cancel(struct connection *);
enum progress connection_collect(struct connection *,uint64_t epoch,uint64_t transition,int *fd);
#endif
