#ifndef G1_LINKED_H
#define G1_LINKED_H
#include "linux_io.h"
#include "debug_child.h"
#include "parent_health.h"
/* Caller owns all storage through trip, recovery and child reap. Single
 * direct fork before any threads. Keep hardware protection live throughout. */
struct linked_parent {
    /* Non-null for a capture experiment. Never a protection provider. */
    struct debug_child *capture, *pinned_capture;
    int journal_dir;
    const char *journal_path;
    struct start_snapshot start;
    struct uart_admission approved;
    struct uart_parent parent;
    struct parent_health health;
    struct g1_custody source;
    struct bridge_pin pin;
    bridge_observe released;
    struct parent_watch watch;
};
/* One pre-fork choice per parent. Caller excludes legacy startup and owns
 * storage through reap. A failed selection never permits silent fallback. */
enum capture_kind { CAPTURE_JOURNAL=1, CAPTURE_ROLLING };
bool linked_select_capture(struct linked_parent *,struct debug_child *,
                           enum capture_kind,const char *exe,const char *boot,
                           const char *stage,int log_dir,unsigned window_ms,uint64_t arm_by_ns);
/* Run before forking the worker and after a selected receiver is ready. */
bool linked_prepare(struct worker_link *,struct debug_child *);
/* Cold native path. After inhibition checks, service parent_tach_step
 * until GT_READY before this call. Continue between turns through admission.
 * Never wait for priming with a worker running. Before the single fork.
 * The worker gets a copy of the exact same node pin as the parent. */
bool linked_bridge_prepare(struct linked_parent *,struct worker_link *,struct linux_providers *);
/* Read before notifying the worker. The parent independently chooses the
 * approved generation, session and absolute cutoff. No worker parameters. */
bool linked_admission(struct linked_parent *,uint64_t,uint32_t,uint64_t,struct uart_admission *);
bool linked_parent_run(struct linked_parent *,struct worker_link *,pid_t,
                       struct uart_admission,uint64_t,uint64_t);
bool linked_worker_arm(struct worker_link *,struct device *,struct linux_io *,
                       const struct linux_providers *,struct uart_admission);
/* Private, single-use SOCK_SEQPACKET pair inherited across fork. One
 * nonblocking attempt per turn. Caller services protection between turns
 * and trips on failure. This packet never grants device access. */
enum link_result { LINK_FAIL=-1, LINK_WAIT, LINK_DONE };
enum link_result linked_ready(int,bool,uint64_t);
enum link_result linked_offer(int,bool,uint64_t,struct uart_admission *);
#endif
