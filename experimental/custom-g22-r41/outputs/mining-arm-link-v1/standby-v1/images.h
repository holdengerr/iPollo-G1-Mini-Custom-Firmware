#ifndef G1_IMAGES_H
#define G1_IMAGES_H
#include "bundle.h"
#include <stdint.h>
struct region {
    uint32_t address, crc;
    struct bytes contents;
};
struct pair_image {
    struct region app_code,app_data,loader_code,loader_data;
};
/* Borrowed read-only regions expire with the owner. No device I/O. */
bool prepare_pair(const struct bundle *,struct pair_image *);
/* Caller owns word and pair until all writes and checks finish. Do not copy. */
struct restart_image { struct pair_image pair; unsigned char word[4]; };
struct owner;
struct session_image;
bool restart_reference_pins(struct bytes out[PARTS]);
bool restart_compatible(const struct bundle *);
bool prepare_restart(const struct owner *,const struct session_image *,struct restart_image *);
#endif
