#include "pool_settings.h"
#include <arpa/inet.h>
#include <string.h>

/* Exact ordered NUL-terminated fields. No fallback to argv, env, DNS or UCI. */
static const char *field(struct bytes *raw,size_t min,size_t max) {
    if (!raw->size) return NULL;
    const unsigned char *end=memchr(raw->data,0,raw->size);
    if (!end) return NULL;
    size_t n=(size_t)(end-raw->data);
    if (n<min || n>max) return NULL;
    for (size_t i=0;i<n;i++) {
        unsigned c=raw->data[i];
        if (c<32 || c>126 || c=='"' || c=='\\') return NULL;
    }
    const char *start=(const char *)raw->data;
    raw->data=end+1;
    raw->size-=n+1;
    return start;
}
bool pool_settings_read(struct bytes raw,struct pool_settings *out) {
    if (!out) return false;
    *out=(struct pool_settings){0};
    if (!raw.data || raw.size>560) return false;
    const char *version=field(&raw,1,16);
    if (!version || strcmp(version,"g1-pool-v1")) return false;
    const char *host=field(&raw,1,INET6_ADDRSTRLEN-1);
    const char *port=field(&raw,1,5);
    if (!host || !port || *port=='0') return false;
    unsigned number=0;
    for (;*port;port++) {
        if (*port<'0'||*port>'9') return false;
        number=number*10+(*port-'0');
    }
    if (number>65535) return false;
    struct pool_settings cfg={0};
    cfg.login.user=field(&raw,1,256);
    cfg.login.pass=field(&raw,0,128);
    cfg.login.agent=field(&raw,1,96);
    if (raw.size || !cfg.login.user || !cfg.login.pass || !cfg.login.agent) return false;
    struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(number)};
    struct sockaddr_in6 b={.sin6_family=AF_INET6,.sin6_port=htons(number)};
    if (inet_pton(AF_INET,host,&a.sin_addr)==1) {
        unsigned first=ntohl(a.sin_addr.s_addr)>>24;
        if (!first || first>=224) return false;
        memcpy(&cfg.address,&a,sizeof a);
        cfg.length=sizeof a;
    } else if (inet_pton(AF_INET6,host,&b.sin6_addr)==1) {
        if (IN6_IS_ADDR_UNSPECIFIED(&b.sin6_addr) || IN6_IS_ADDR_MULTICAST(&b.sin6_addr)
            || IN6_IS_ADDR_V4MAPPED(&b.sin6_addr) || IN6_IS_ADDR_LINKLOCAL(&b.sin6_addr))
            return false;
        memcpy(&cfg.address,&b,sizeof b);
        cfg.length=sizeof b;
    } else return false;
    *out=cfg;
    return true;
}
