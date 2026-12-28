#ifndef G1_TACH_H
#define G1_TACH_H
#include <stdbool.h>
#include <stdint.h>
struct sv_frame;

enum g1_tach_result { GT_STOP=-1, GT_PRIMING=0, GT_READY=1 };
struct g1_tach {
    /* Zero initialize, supplying these three verified, immutable inputs. */
    uint64_t boot, birth;
    uint32_t pid;
    /* Private state. One serialized owner. */
    uint64_t previous, latest, floor, checked, epoch, dev, ino;
    uint32_t rpm[4];
    bool failed;
};

/* Prime before supervisor admission. Any failure is sticky. */
enum g1_tach_result g1_tach_poll(struct g1_tach *s);
/* Call only after READY. Caller supplies the current boot and monotonic ms.
 * Updates only tach fields, never PWM, temperature or watchdog evidence. */
bool g1_tach_frame(struct g1_tach *s,struct sv_frame *f);
#endif
