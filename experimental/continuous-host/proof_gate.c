/* Exact CMD00/CMD04 validation gate for a single serialized G1 work generation.
 * The transport owner must send CMD05 promptly before invoking this program.
 * Exit 0: valid cycle for this CMD00. Exit 1: invalid pair. Exit 2: input error.
 */
#include "stage_d_host_math.h"
#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { WORK_SIZE = 260, RESULT_SIZE = 186 };

static unsigned crc16(const uint8_t *p, size_t n)
{
    unsigned crc = 0;
    for (size_t i = 0; i < n; ++i) {
        crc ^= (unsigned)p[i] << 8;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc & 0x8000u) ? ((crc << 1) ^ 0x1021u) & 0xffffu : (crc << 1) & 0xffffu;
    }
    return crc;
}

static int load_exact(const char *path, uint8_t *data, size_t expected)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(data, 1, expected, f);
    int next = fgetc(f);
    int bad = ferror(f) || n != expected || next != EOF;
    if (fclose(f)) bad = 1;
    return bad ? -1 : 0;
}

static int frame_ok(const uint8_t *data, size_t n, unsigned command)
{
    if (data[0] != 0xff || data[1] != 0x55 || data[2] != command || data[3] > 9)
        return 0;
    unsigned stored = ((unsigned)data[n-2] << 8) | data[n-1];
    return stored == crc16(data + 2, n - 4);
}

int main(int argc, char **argv)
{
    uint8_t work[WORK_SIZE], result[RESULT_SIZE];
    if (argc != 3) {
        fprintf(stderr, "usage: proof_gate WORK_FRAME RESULT_FRAME\n");
        return 2;
    }
    if (load_exact(argv[1], work, sizeof(work)) || load_exact(argv[2], result, sizeof(result))) {
        fprintf(stderr, "input_error: exact regular frame files required\n");
        return 2;
    }
    if (!frame_ok(work, sizeof(work), 0)) {
        puts("invalid:work_frame");
        return 1;
    }
    if (!frame_ok(result, sizeof(result), 4)) {
        puts("invalid:result_frame");
        return 1;
    }
    if (!g1_stage_d_cycle(work, result)) {
        puts("invalid:cycle_or_header");
        return 1;
    }
    puts("valid:exact_work_cycle");
    return 0;
}
