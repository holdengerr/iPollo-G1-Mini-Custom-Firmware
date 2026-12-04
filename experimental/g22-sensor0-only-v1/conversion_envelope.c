#include <stdint.h>

uint32_t g1_sensor_convert(uint32_t);
uint32_t reference_convert(uint32_t);

void _start(void)
{
    int status = 0;
    for (int32_t delta = -4088; delta <= 8188; ++delta) {
        if (g1_sensor_convert((uint32_t)delta) != reference_convert((uint32_t)delta)) {
            status = 1;
            break;
        }
    }
    register int result __asm__("a0") = status;
    register int syscall __asm__("a7") = 93;
    __asm__ volatile("ecall" : : "r"(result), "r"(syscall) : "memory");
    __builtin_unreachable();
}
