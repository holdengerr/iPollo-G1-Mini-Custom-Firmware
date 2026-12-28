#ifndef G1_POOL_SETTINGS_H
#define G1_POOL_SETTINGS_H
#include "bundle.h"
#include "pool_connect.h"
/* Login views borrow the immutable settings for the full owner lifetime. */
struct pool_settings {
    struct sockaddr_storage address;
    socklen_t length;
    struct g1_pool_login login;
};
bool pool_settings_read(struct bytes,struct pool_settings *);
#endif
