#include "core_bus.h"
#include <errno.h>
#include <unistd.h>

enum { DATA0=0x4f000260, DATA1=0x4f000264, COMMAND=0x4f000268 };

static void pack(unsigned char *p, uint32_t v)
{
    for (int i=0;i<4;i++) p[i]=(unsigned char)(v>>(24-8*i));
}

static bool transfer(struct core_bus *b, unsigned char *p, int n, bool input)
{
    ++b->step;
    ssize_t rc=input ? read(b->fd,p,n) : write(b->fd,p,n);
    b->last_errno=rc<0 ? errno : 0;
    b->last_return=(int)rc;
    if (rc==n) return true;
    return false;
}

static bool get(struct core_bus *b, uint32_t reg, uint32_t *word)
{
    unsigned char p[4];
    pack(p,reg);
    if (!transfer(b,p,4,false) || !transfer(b,p,4,true)) return false;
    *word=((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
    return true;
}

static bool put(struct core_bus *b,uint32_t reg,uint32_t word)
{
    unsigned char p[8];
    pack(p,reg);
    pack(p+4,word);
    return transfer(b,p,8,false);
}

static bool zero(struct core_bus *b,uint32_t reg)
{
    uint32_t v;
    return get(b,reg,&v) && v==0;
}

static bool fail(struct core_bus *b)
{
    if (b) { b->phase=CB_FAILED; b->idle_observed=false; }
    return false;
}

bool cb_prepare(struct core_bus *b,int fd)
{
    if (!b || b->phase!=CB_NEW || fd<0 || b->step || b->tolerated) return fail(b);
    b->fd=fd;
    if (!zero(b,COMMAND) || !get(b,DATA0,&b->baseline) ||
        !put(b,DATA0,0) || !zero(b,DATA0) ||
        !put(b,DATA1,0) || !zero(b,DATA1) ||
        !zero(b,COMMAND) || !zero(b,DATA0)) return fail(b);
    b->idle_observed=true;
    b->phase=CB_CLEAR;
    return true;
}

/* Low-level transfer for the rs_issue owner. A negative command return,
 * even ENXIO, is terminal. The owner must also independently account for
 * the attempt and supply fresh sequence evidence before returning. */
bool cb_issue(void *ctx,uint32_t command)
{
    struct core_bus *b=ctx;
    if (!b || b->phase!=CB_CLEAR || b->step!=14 || command!=0xc0018b02u)
        return fail(b);
    b->idle_observed=false;
    if (!put(b,COMMAND,command)) return fail(b);
    b->phase=CB_ISSUED;
    return true;
}

/* Called only by rs_read after its monotonic settlement gate. No poll. */
bool cb_result(void *ctx,uint32_t *out)
{
    struct core_bus *b=ctx;
    uint32_t repeated;
    if (!b || !out || b->phase!=CB_ISSUED || b->step!=15 ||
        !zero(b,COMMAND) || !get(b,DATA0,&b->raw) || (b->raw!=0x23040000u && b->raw!=0x24040000u) ||
        !zero(b,DATA1) || !get(b,DATA0,&repeated) || repeated!=b->raw ||
        !zero(b,COMMAND))
        return fail(b);
    b->phase=CB_RESULT;
    b->idle_observed=true;
    *out=b->raw;
    return true;
}
