#include <stdint.h>

static uint32_t read_word(uint32_t address)
{
    return *(volatile const uint32_t *)(uintptr_t)address;
}

static void write_word(uint32_t address, uint32_t value)
{
    *(volatile uint32_t *)(uintptr_t)address = value;
}

static void delay(void)
{
    volatile uint32_t remaining = 10000;
    while (remaining-- != 0) {}
}

static uint32_t checksum(uint32_t address, uint32_t words)
{
    uint32_t crc = UINT32_MAX;
    for (uint32_t i = 0; i < words; ++i, address += 4) {
        uint32_t value = read_word(address);
        for (unsigned bit = 0; bit < 32; ++bit) {
            uint32_t feedback = ((crc >> 31) ^ (value >> 31)) & 1u;
            crc <<= 1;
            if (feedback != 0)
                crc ^= 0x04c11db7u;
            value <<= 1;
        }
    }
    return crc;
}

/* The assembly entry performs the non-linking application transfer. */
unsigned loader_prepare(void)
{
    write_word(0x40000080u, read_word(0x40000080u) & ~0x10u);
    delay();
    write_word(0x4000010cu, 0x10001u);
    write_word(0x40000110u, 0x33000000u);
    write_word(0x40000114u, 0xc8u);
    write_word(0x4000010cu, 0x10000u);
    delay();
    write_word(0x40000080u, 0x64313u);
    delay();
    write_word(0x40000014u, 0xa38abu);
    write_word(0x4f00000cu, 0xf00u);
    write_word(0x4f000010u, 0x80007eu);
    write_word(0x4f000014u, 0);

    uint32_t app_code = read_word(0x4f000210u);
    uint32_t app_data = read_word(0x4f000214u);
    uint32_t loader_code = read_word(0x4f000218u);
    uint32_t loader_data = read_word(0x4f00021cu);
    if (app_code == 0 || app_code > 0x3c00u || app_data != 1 ||
        loader_code == 0 || loader_code > 0x800u || loader_data != 1)
        return 0;

    write_word(0x4f000200u, checksum(0x10000u, app_code));
    write_word(0x4f000204u, checksum(0x3000u, app_data));
    write_word(0x4f000208u, checksum(0x1000u, loader_code));
    write_word(0x4f00020cu, checksum(0x1f000u, loader_data));
    write_word(0x4f000004u, 0x10e00u);
    return 1;
}
