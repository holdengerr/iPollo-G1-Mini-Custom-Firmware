#include "pool_parser.h"
#include <string.h>

/* Closed JSON subset with fixed nesting, no escapes or dynamic allocation. */
struct reader { const char *p, *end; };
struct span { const char *p; size_t n; };

static void spaces(struct reader *r)
{
    while (r->p<r->end && *r->p==' ') ++r->p;
}

static bool take(struct reader *r, const char *text)
{
    spaces(r);
    size_t n=strlen(text);
    if (n>(size_t)(r->end-r->p) || memcmp(r->p,text,n)) return false;
    r->p+=n;
    return true;
}

static bool string(struct reader *r, struct span *s)
{
    if (!take(r,"\"")) return false;
    s->p=r->p;
    while (r->p<r->end && *r->p!='"') ++r->p;
    if (r->p==r->end) return false;
    s->n=(size_t)(r->p-s->p);
    ++r->p;
    return true;
}

static bool equal(struct span s, const char *text)
{
    return s.n==strlen(text) && !memcmp(s.p,text,s.n);
}

static int key(struct reader *r, const char *const *names, unsigned *seen)
{
    struct span name;
    if (!string(r,&name) || !take(r,":")) return -1;
    for (int k=0;names[k];k++) {
        if (!equal(name,names[k])) continue;
        if (*seen & (1u<<k)) return -1;
        *seen|=1u<<k;
        return k;
    }
    return -1;
}

static bool number(struct reader *r, uint64_t *value)
{
    spaces(r);
    const char *start=r->p;
    uint64_t v=0;
    while (r->p<r->end && *r->p>='0' && *r->p<='9') {
        unsigned d=(unsigned)(*r->p++ - '0');
        if (v>(UINT64_MAX-d)/10) return false;
        v=10*v+d;
    }
    if (start==r->p || (*start=='0' && r->p-start!=1)) return false;
    *value=v;
    return true;
}

static int hex(char c)
{
    if ('0'<=c && c<='9') return c-'0';
    if ('a'<=c && c<='f') return c-'a'+10;
    if ('A'<=c && c<='F') return c-'A'+10;
    return -1;
}

static bool job(struct reader *r, struct gpp_message *m)
{
    static const char *const keys[]={"height","difficulty","job_id","pre_pow","clean_jobs",NULL};
    unsigned seen=0;
    if (!take(r,"{")) return false;
    do {
        struct span s;
        uint64_t n;
        switch (key(r,keys,&seen)) {
        case 0:
            if (!number(r,&n) || !n || n>UINT32_MAX) return false;
            m->job.height=(uint32_t)n;
            break;
        case 1:
            if (!number(r,&n) || !n || n>UINT32_MAX) return false;
            m->job.difficulty=n;
            break;
        case 2:
            if (!number(r,&m->job.job_id)) return false;
            break;
        case 3:
            if (!string(r,&s) || s.n!=2*sizeof m->job.header) return false;
            for (unsigned i=0;i<sizeof m->job.header;i++) {
                int h=hex(s.p[2*i]), l=hex(s.p[2*i+1]);
                if (h<0 || l<0) return false;
                m->job.header[i]=(uint8_t)(16*h+l);
            }
            break;
        case 4:
            m->clean_present=true;
            m->clean=take(r,"true");
            if (!m->clean && !take(r,"false")) return false;
            break;
        default: return false;
        }
    } while (take(r,","));
    return (seen&15u)==15u && take(r,"}");
}

static bool stale(struct reader *r)
{
    static const char *const keys[]={"code","message",NULL};
    unsigned seen=0;
    if (!take(r,"{")) return false;
    do {
        switch (key(r,keys,&seen)) {
        case 0: if (!take(r,"-32503")) return false; break;
        case 1: if (!take(r,"\"Solution submitted too late\"")) return false; break;
        default: return false;
        }
    } while (take(r,","));
    return seen==3 && take(r,"}");
}

static bool parse(struct reader *r, size_t len, struct gpp_message *m)
{
    static const char *const keys[]={"id","method","jsonrpc","params","result","error",NULL};
    enum { ID=1, METHOD=2, VERSION=4, PARAMS=8, RESULT=16, ERROR=32 };
    enum { NONE, NIL, OK, NO, TEMPLATE } result=NONE;
    struct span method={0};
    bool late=false;
    unsigned seen=0;
    if (!take(r,"{")) return false;
    do {
        struct span id;
        switch (key(r,keys,&seen)) {
        case 0:
            if (!string(r,&id) || !id.n || id.n>8 || id.p[0]=='0') return false;
            if (!equal(id,"Stratum")) {
                for (size_t i=0;i<id.n;i++) if (id.p[i]<'0' || id.p[i]>'9') return false;
            }
            memcpy(m->id,id.p,id.n);
            break;
        case 1: if (!string(r,&method)) return false; break;
        case 2: if (!take(r,"\"2.0\"")) return false; break;
        case 3: if ((seen&RESULT) || !job(r,m)) return false; break;
        case 4:
            if (seen&PARAMS) return false;
            if (take(r,"null")) result=NIL;
            else if (take(r,"\"ok\"")) result=OK;
            else if (take(r,"false")) result=NO;
            else if (job(r,m)) result=TEMPLATE;
            else return false;
            break;
        case 5:
            late=!take(r,"null");
            if (late && !stale(r)) return false;
            break;
        default: return false;
        }
    } while (take(r,","));
    if (!take(r,"}")) return false;
    spaces(r);
    if (r->p!=r->end) return false;
    if (seen&PARAMS) {
        if ((seen&ERROR) || !equal(method,"job") ||
            ((seen&ID) && strcmp(m->id,"Stratum"))) return false;
        m->kind=GPP_JOB;
        return true;
    }
    if (!(seen&ID) || !strcmp(m->id,"Stratum") || (result!=TEMPLATE && len>GPP_MAX_REPLY)) return false;
    if (!strcmp(m->id,"1")) {
        if (late || result!=OK || ((seen&METHOD) && !equal(method,"login"))) return false;
        m->kind=GPP_LOGIN;
    } else if (!strcmp(m->id,"2")) {
        if (late || result!=TEMPLATE || ((seen&METHOD) && !equal(method,"getjobtemplate"))) return false;
        m->kind=GPP_TEMPLATE;
    } else {
        if (!m->id[3] || ((seen&METHOD) && !equal(method,"submit"))) return false;
        if (late && (result==NIL || result==NONE)) m->kind=GPP_STALE;
        else if (!late && result==OK) m->kind=GPP_ACCEPT;
        else if (!late && result==NO && (seen&ERROR) && !(seen&(VERSION|METHOD))) m->kind=GPP_REJECT;
        else return false;
    }
    return true;
}

bool gpp_parse(const char *line, size_t len, struct gpp_message *out)
{
    if (!out) return false;
    memset(out,0,sizeof *out);
    if (!line || !len || len>GPP_MAX_LINE) return false;
    for (size_t i=0;i<len;i++) {
        unsigned char c=(unsigned char)line[i];
        if (c<32 || c>126 || c=='\\') return false;
    }
    struct reader r={line,line+len};
    if (parse(&r,len,out)) return true;
    memset(out,0,sizeof *out);
    return false;
}
