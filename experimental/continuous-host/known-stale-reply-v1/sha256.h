#ifndef G22_SHA256_H
#define G22_SHA256_H

#include <stddef.h>

void g22_sha256(const void *data, size_t len, char out[65]);
int g22_sha256_fd(int fd, char out[65]);

#endif
