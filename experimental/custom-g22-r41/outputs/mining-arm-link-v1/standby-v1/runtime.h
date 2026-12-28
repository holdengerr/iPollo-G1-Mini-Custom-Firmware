#ifndef G1_RUNTIME_H
#define G1_RUNTIME_H
#include "owner.h"
#include "uart_linux.h"
#include "connection.h"
#include "startup.h"

/* Borrowed, single owner. After supervised A4 only. The outer loop owns
 * rail service, Stop, expiry and cleanup. Any failure ends this session. */
/* Start with *pool == -1. Only CONNECTED permits login service. Caller
 * retains any returned FD even on failure and must reap a pending worker. */
enum progress runtime_attach(struct startup *,struct scheduler *,
                    struct connection *,int *pool,struct nr_ops limits);
int runtime_login(struct nr *,uint64_t cutoff);
bool runtime_work(struct owner *,struct nr *,struct demand,struct rail_actor *);
#endif
