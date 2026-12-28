#define _GNU_SOURCE
#include "connection.h"
#include <errno.h>
#include <string.h>
#include <unistd.h>

static uint64_t stamp(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) return UINT64_MAX;
    return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}
static void *connect_once(void *arg) {
    struct connection *c=arg;
    if (!atomic_load(&c->canceled) && stamp()<c->by)
        c->result=g1_pool_open((const struct sockaddr *)&c->settings.address,
            c->settings.length,&c->settings.login,c->by);
    return NULL;
}
bool connection_begin(struct connection *c,const struct pool_settings *s,
                      uint64_t epoch,uint64_t transition,uint64_t by) {
    uint64_t now=stamp();
    if (!epoch || !transition || !s || c->running || by<=now || by-now>500) return false;
    c->settings=*s;
    c->epoch=epoch;
    c->transition=transition;
    c->by=by;
    c->result=-1;
    atomic_init(&c->canceled,false);
    c->running=pthread_create(&c->thread,NULL,connect_once,c)==0;
    return c->running;
}
void connection_cancel(struct connection *c) {
    if (c->running) atomic_store(&c->canceled,true);
}
enum progress connection_collect(struct connection *c,uint64_t epoch,uint64_t transition,int *fd) {
    if (!c->running) return FAILED_LOGIN;
    if (!fd || *fd!=-1) { connection_cancel(c); return FAILED_REAP_PENDING; }
    if (epoch!=c->epoch || transition!=c->transition) connection_cancel(c);
    int rc=pthread_tryjoin_np(c->thread,NULL);
    if (rc==EBUSY && stamp()<c->by) return WAITING;
    if (rc) { connection_cancel(c); return FAILED_REAP_PENDING; }
    c->running=false;
    memset(&c->settings,0,sizeof c->settings);
    int result=c->result;
    c->result=-1;
    if (atomic_load(&c->canceled) || stamp()>=c->by) {
        if (result>=0) close(result);
        return atomic_load(&c->canceled)?DISCARDED:FAILED_LOGIN;
    }
    if (result<0) return FAILED_LOGIN;
    *fd=result;
    return CONNECTED;
}
