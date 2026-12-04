/* Reuse the exact native map parser, preparation and block writers. */
#define main unused_device_entry
#define write capture_write
#include "custom-mcu-loader.c"
#undef write
#undef main

#include <assert.h>

static uint32_t captured_addresses[0x5000];
static uint32_t captured_values[0x5000];
static size_t captured;

ssize_t capture_write(int fd, const void *source, size_t count)
{
    const unsigned char *p = source;
    assert(fd == -112 && count == 8 && captured < 0x5000);
    captured_addresses[captured] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
                                   (uint32_t)p[2] << 8 | p[3];
    captured_values[captured++] = (uint32_t)p[4] << 24 | (uint32_t)p[5] << 16 |
                                  (uint32_t)p[6] << 8 | p[7];
    return (ssize_t)count;
}

static void verify_span(size_t *cursor, uint32_t start, uint32_t end,
                        const unsigned char *bytes)
{
    for (uint32_t address = start; address < end; address += 4, bytes += 4) {
        uint32_t value = (uint32_t)bytes[3] << 24 | (uint32_t)bytes[2] << 16 |
                         (uint32_t)bytes[1] << 8 | bytes[0];
        assert(*cursor < captured && captured_addresses[*cursor] == address &&
               captured_values[*cursor] == value);
        ++*cursor;
    }
}

int main(int argc, char **argv)
{
    struct fw_image app = {0}, loader = {0};
    assert(argc == 9);
    assert(prepare_image(&app, argv[1], argv[2], 1) == -1);
    assert(prepare_image(&loader, argv[3], argv[4], 0) == -1);
    assert(captured == 0);
    free(app.data);
    free(loader.data);

    assert(prepare_image(&app, argv[5], argv[6], 1) == 0);
    assert(prepare_image(&loader, argv[7], argv[8], 0) == 0);
    assert(app.map.code_start == 0x10000 && app.map.data_start == 0x3000 && app.map.data_end == 0x3004);
    assert(loader.map.code_start == 0x1000 && loader.map.data_start == 0x1f000 && loader.map.data_end == 0x1f004);
    assert(captured == 0);

    struct mcu fixture = {.fd = -112, .bus = 0};
    stock_write_compat = 1;
    verbose = 0;
    assert(write_app(&fixture, &app) == 0 && write_loader(&fixture, &loader) == 0);
    size_t cursor = 0;
    verify_span(&cursor, app.map.code_start, app.map.code_end, app.data + 0xd000);
    verify_span(&cursor, app.map.data_start, app.map.data_end, app.data);
    verify_span(&cursor, loader.map.code_start, loader.map.code_end, loader.data);
    verify_span(&cursor, loader.map.data_start, loader.map.data_end, loader.data + 0x1e000);
    assert(cursor == captured);
    printf("%08x %08x %08x %08x %zu\n", app.code_crc, app.data_crc,
           loader.code_crc, loader.data_crc, captured);
    free(app.data);
    free(loader.data);
    return 0;
}
