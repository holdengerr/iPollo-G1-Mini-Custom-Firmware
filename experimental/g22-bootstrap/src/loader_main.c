#include <stdint.h>
#include <stdbool.h>

static uint32_t read32(uint32_t address)
{
    return *(volatile const uint32_t *)(uintptr_t)address;
}

static void write32(uint32_t address, uint32_t value)
{
    *(volatile uint32_t *)(uintptr_t)address = value;
}

static void spin(uint32_t count)
{
    volatile uint32_t left = count;
    while (left--) {}
}

static uint32_t crc_words(uint32_t address, uint32_t count)
{
    uint32_t crc = UINT32_MAX;
    for (uint32_t index = 0; index < count; ++index, address += 4u) {
        uint32_t value = read32(address);
        for (unsigned bit = 0; bit < 32; ++bit) {
            bool top = (crc & 0x80000000u) != 0;
            crc <<= 1;
            if (top) crc ^= 0x04c11db7u;
            if (value & 0x80000000u) crc ^= 0x04c11db7u;
            value <<= 1;
        }
    }
    return crc;
}

__attribute__((noreturn, noipa))
void full_loader_main(void)
{
    write32(0x40000080u, read32(0x40000080u) & ~0x10u);
    spin(10000u);
    write32(0x4000010cu, 0x10001u);
    write32(0x40000110u, 0x33000000u);
    write32(0x40000114u, 0xc8u);
    write32(0x4000010cu, 0x10000u);
    spin(10000u);
    write32(0x40000080u, 0x64313u);
    spin(10000u);
    write32(0x40000014u, 0xa38abu);
    write32(0x4f00000cu, 0xf00u);
    write32(0x4f000010u, 0x80007eu);
    write32(0x4f000014u, 0u);

    write32(0x4f000200u, crc_words(0x10000u, read32(0x4f000210u)));
    write32(0x4f000204u, crc_words(0x3000u, read32(0x4f000214u)));
    write32(0x4f000208u, crc_words(0x1000u, read32(0x4f000218u)));
    write32(0x4f00020cu, crc_words(0x1e000u, read32(0x4f00021cu)));
    write32(0x4f000004u, 0x10e00u);
    ((void (*)(void))(uintptr_t)0x10000u)();
    for (;;) {}
}
