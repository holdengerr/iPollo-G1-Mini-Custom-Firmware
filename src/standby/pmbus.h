/* PMBus master for the ISL68127, driven from Linux through the G22 port register 4f000004.
 * Every byte's ACK, both line levels and the PEC are checked. No retries inside. */
#ifndef PMBUS_H
#define PMBUS_H
#include <stdbool.h>
#include <stdint.h>

struct port {                       /* one 32-bit register; both calls return false on link failure */
    bool (*get)(void *, uint32_t *);
    bool (*put)(void *, uint32_t);
    void *context;
    uint32_t base;                  /* bits outside the two bus pins, fixed by pm_open */
    unsigned long repeats;          /* line writes that had to be sent again */
};
enum pm_result { PM_OK, PM_NACK_ADDRESS, PM_NACK_COMMAND, PM_NACK_DATA, PM_NACK_READ,
                 PM_SCL_LOW, PM_SDA_LOW, PM_PEC, PM_LINK, PM_LENGTH };
const char *pm_name(enum pm_result);
enum pm_result pm_open(struct port *);                      /* checks that the bus is idle */
/* Reads n bytes plus PEC. raw[] is written only on PM_OK. */
enum pm_result pm_read(struct port *, uint8_t addr, uint8_t cmd, uint8_t *raw, unsigned n);
/* Reads a counted block of exactly n bytes plus PEC. */
enum pm_result pm_block(struct port *, uint8_t addr, uint8_t cmd, uint8_t *raw, unsigned n);
/* Writes n bytes plus PEC, so a corrupted write is refused by the device. */
enum pm_result pm_write(struct port *, uint8_t addr, uint8_t cmd, const uint8_t *data, unsigned n);
#endif
