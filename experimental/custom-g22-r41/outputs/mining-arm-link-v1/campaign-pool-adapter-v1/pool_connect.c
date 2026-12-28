#define _GNU_SOURCE
#include "pool_connect.h"
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

static int remaining(uint64_t end)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)<0) return -1;
    uint64_t now=(uint64_t)t.tv_sec*1000u+(uint64_t)t.tv_nsec/1000000u;
    if (now>=end) { errno=ETIMEDOUT; return -1; }
    if (end-now>5000) { errno=EINVAL; return -1; }
    return (int)(end-now);
}

static int field(struct iovec *v,const char *s,size_t min,size_t max)
{
    if (!s) return 0;
    size_t n=strnlen(s,max+1);
    if (n<min || n>max) return 0;
    for (size_t i=0;i<n;i++) {
        unsigned char ch=(unsigned char)s[i];
        if (ch<32 || ch>126 || ch=='"' || ch=='\\') return 0;
    }
    *v=(struct iovec){(void *)s,n};
    return 1;
}

static int target(const struct sockaddr *p,socklen_t n)
{
    if (!p || n<sizeof p->sa_family) return 0;
    if (p->sa_family==AF_INET && n==sizeof(struct sockaddr_in)) {
        struct sockaddr_in a;
        memcpy(&a,p,sizeof a);
        uint32_t ip=ntohl(a.sin_addr.s_addr);
        return a.sin_port && (ip>>24)!=0 && (ip>>24)<224;
    }
    if (p->sa_family==AF_INET6 && n==sizeof(struct sockaddr_in6)) {
        struct sockaddr_in6 a;
        memcpy(&a,p,sizeof a);
        return a.sin6_port && !IN6_IS_ADDR_UNSPECIFIED(&a.sin6_addr) &&
            !IN6_IS_ADDR_MULTICAST(&a.sin6_addr) && !IN6_IS_ADDR_V4MAPPED(&a.sin6_addr);
    }
    return 0;
}

int g1_pool_open(const struct sockaddr *endpoint,socklen_t length,
                 const struct g1_pool_login *login,uint64_t end_ms)
{
    /* Scatter-write avoids formatting copies of credential strings. */
    static char prefix[]="{\"jsonrpc\":\"2.0\",\"id\":\"1\",\"method\":\"login\",\"params\":{\"login\":\"";
    static char middle[]="\",\"pass\":\"", agent[]="\",\"agent\":\"", tail[]="\"}}\n";
    struct iovec v[7]={
        [0]={prefix,sizeof prefix-1}, [2]={middle,sizeof middle-1},
        [4]={agent,sizeof agent-1}, [6]={tail,sizeof tail-1}
    };
    if (!target(endpoint,length) || !login ||
        !field(v+1,login->user,1,256) || !field(v+3,login->pass,0,128) ||
        !field(v+5,login->agent,1,96)) { errno=EINVAL; return -1; }
    size_t total=0;
    for (unsigned i=0;i<7;i++) total+=v[i].iov_len;
    if (remaining(end_ms)<0) return -1;
    int err=0;
    int fd=socket(endpoint->sa_family,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,IPPROTO_TCP);
    if (fd<0) return -1;
    if (remaining(end_ms)<0) goto fail;
    if (connect(fd,endpoint,length)<0 && errno!=EINPROGRESS) goto fail;
    int wait=remaining(end_ms);
    if (wait<0) goto fail;
    struct pollfd p={fd,POLLOUT,0};
    int rc=poll(&p,1,wait);
    if (rc<0) goto fail;
    if (!rc) { errno=ETIMEDOUT; goto fail; }
    socklen_t n=sizeof err;
    if (getsockopt(fd,SOL_SOCKET,SO_ERROR,&err,&n)<0) goto fail;
    if (n!=sizeof err || err || p.revents!=POLLOUT) {
        errno=err ? err : EIO;
        goto fail;
    }
    if (remaining(end_ms)<0) goto fail;
    struct msghdr msg={.msg_iov=v,.msg_iovlen=7};
    ssize_t sent=sendmsg(fd,&msg,MSG_NOSIGNAL);
    if (sent<0) goto fail;
    if ((size_t)sent!=total) { errno=EIO; goto fail; }
    if (remaining(end_ms)<0) goto fail;
    return fd;
fail:
    err=errno;
    close(fd);
    errno=err;
    return -1;
}
