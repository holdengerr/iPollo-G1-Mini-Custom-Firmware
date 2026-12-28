#include <stdint.h>

uint32_t g1_sensor_convert(uint32_t);
uint32_t reference_convert(uint32_t);

void _start(void)
{
    int status = 0;
    for (uint32_t value = 0; value <= 4092u; ++value) {
        if (g1_sensor_convert(value) != reference_convert(value)) {
            status = 1;
            break;
        }
    }
    register int result __asm__("a0") = status;
    register int syscall __asm__("a7") = 93;
    __asm__ volatile("ecall" : : "r"(result), "r"(syscall) : "memory");
    for (;;) {}
}
