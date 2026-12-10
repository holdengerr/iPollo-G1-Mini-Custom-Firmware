/* Exercise the project-owned native image parser and exact transfer writes offline. */
#define main unused_device_entry
#define write capture_write
#include "custom-mcu-loader.c"
#undef write
#undef main

#include <assert.h>

static uint32_t addresses[0x5000], words[0x5000];
static size_t captured;

ssize_t capture_write(int fd, const void *source, size_t count)
{
    const unsigned char *p = source;
    assert(fd == -112 && count == 8 && captured < 0x5000);
    addresses[captured] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
                          (uint32_t)p[2] << 8 | p[3];
    words[captured++] = (uint32_t)p[4] << 24 | (uint32_t)p[5] << 16 |
                        (uint32_t)p[6] << 8 | p[7];
    return (ssize_t)count;
}

static void check_span(size_t *at, uint32_t start, uint32_t end,
                       const unsigned char *bytes)
{
    for (uint32_t address = start; address < end; address += 4, bytes += 4) {
        const uint32_t word = (uint32_t)bytes[3] << 24 | (uint32_t)bytes[2] << 16 |
                              (uint32_t)bytes[1] << 8 | bytes[0];
        assert(*at < captured && addresses[*at] == address && words[*at] == word);
        ++*at;
    }
}

int main(int argc, char **argv)
{
    struct fw_image app = {0}, loader = {0};
    assert(argc == 5);
    assert(prepare_image(&app, argv[1], argv[2], 1) == 0);
    assert(prepare_image(&loader, argv[3], argv[4], 0) == 0);
    assert(app.map.code_start == 0x10000 && app.map.data_start == 0x3000 &&
           app.map.data_end == 0x3004);
    assert(loader.map.code_start == 0x1000 && loader.map.code_end == 0x1ec4 &&
           loader.map.data_start == 0x1f000 && loader.map.data_end == 0x1f73c);
    struct mcu fixture = {.fd = -112, .bus = 0};
    stock_write_compat = 1;
    verbose = 0;
    assert(write_app(&fixture, &app) == 0 && write_loader(&fixture, &loader) == 0);
    size_t at = 0;
    check_span(&at, app.map.code_start, app.map.code_end, app.data + 0xd000);
    check_span(&at, app.map.data_start, app.map.data_end, app.data);
    check_span(&at, loader.map.code_start, loader.map.code_end, loader.data);
    check_span(&at, loader.map.data_start, loader.map.data_end, loader.data + 0x1e000);
    assert(at == captured);
    printf("%08x %08x %08x %08x %zu\n", app.code_crc, app.data_crc,
           loader.code_crc, loader.data_crc, captured);
    free(app.data);
    free(loader.data);
    return 0;
}
