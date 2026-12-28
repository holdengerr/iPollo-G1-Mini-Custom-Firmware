#ifndef G1_CORE_BUS_H
#define G1_CORE_BUS_H
#include <stdint.h>
#include <stdbool.h>

/* One attempt. Borrow the sole owner's selected, locked I2C descriptor.
 * No open, reselection, retries, sleeps, or writes outside these three slots.
 * Local attempt counts never substitute for the external sequence witness. */
enum cb_phase { CB_NEW, CB_CLEAR, CB_ISSUED, CB_RESULT, CB_FAILED };
struct core_bus {
    int fd;
    enum cb_phase phase;
    uint32_t baseline, raw;
    unsigned step, tolerated;
    int last_errno, last_return;
    bool idle_observed;
};
bool cb_prepare(struct core_bus *, int selected_fd);
bool cb_issue(void *, uint32_t);
bool cb_result(void *, uint32_t *);
#endif
