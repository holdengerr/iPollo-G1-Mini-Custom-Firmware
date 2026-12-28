#ifndef G1_CONTROL_H
#define G1_CONTROL_H
#include "owner.h"
#ifndef G1_CONTROL_PATH
#define G1_CONTROL_PATH "/var/run/g1-power/control"
#endif
/* The owner loop must service protection before calling this pump.
 * No wait for clients. A zero start budget disables both starting operations. */
struct control { int listener,peer; uint64_t expires; dev_t dev; ino_t ino; pid_t pid; };
bool control_open(struct control *);
/* One cold entry with fresh zeroed storage, an already provisioned journal
 * and independent protection active. Never auto-provision or retry. */
bool control_boot(struct control *,struct owner *,const char *,
                  void (*)(void *),uint64_t (*)(void *),void *,struct stop_channel);
enum control_result { CONTROL_ERROR=-1, CONTROL_CLEAR, CONTROL_BUSY };
/* CLEAR means no peer retained and a nonblocking accept observed an empty queue. */
enum control_result control_poll(struct control *,struct owner *,uint64_t start_budget_ms);
void control_close(struct control *);
#endif
