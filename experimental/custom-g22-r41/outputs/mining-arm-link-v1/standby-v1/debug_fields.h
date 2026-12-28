/* Diagnostic observations only. Never used to authorize work or cooling.
 * New zeroed stream for each receiver. Discard the stream on a capture gap. */
#ifndef G1_DEBUG_FIELDS_H
#define G1_DEBUG_FIELDS_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* Firmware label and printed digits only. Command, page and units unknown. */
struct rail_word {
    unsigned raw_decimal, count;
    int64_t first_ms, last_ms;
    int present;
};
struct debug_fields {
    struct rail_word ddr, core;
    char window[32];
    int64_t times[32];
    unsigned used, setup;
};

static int ends_with(const struct debug_fields *s, const char *tag)
{
    size_t n = strlen(tag);
    return n <= s->used && memcmp(s->window+s->used-n, tag, n)==0;
}

static void observe_word(struct debug_fields *s, const char *tag, struct rail_word *w)
{
    size_t n = strlen(tag);
    if (ends_with(s,tag)) w->present = 0;
    /* Require the observed line start and scale separator. Neither a clipped
     * stream head nor a longer scale such as 10000 establishes a value. */
    if (s->used < n+18 || !ends_with(s," / 1000 ")) return;
    size_t pos = s->used-n-16;
    if (memcmp(s->window+pos-2,"\r\n",2) || memcmp(s->window+pos,tag,n)) return;
    unsigned raw_decimal = 0;
    for (size_t j=0;j<8;j++) {
        unsigned digit = (unsigned)(s->window[pos+n+j]-'0');
        if (digit>9) return;
        raw_decimal = raw_decimal*10+digit;
    }
    *w = (struct rail_word){raw_decimal,w->count+1,s->times[pos],s->times[s->used-1],1};
}

static void observe_fields(struct debug_fields *s, const unsigned char *buf, size_t len, int64_t ms)
{
    for (size_t i=0;i<len;i++) {
        if (s->used==sizeof s->window) {
            s->used--;
            memmove(s->window,s->window+1,s->used);
            memmove(s->times,s->times+1,s->used*sizeof s->times[0]);
        }
        s->window[s->used]=(char)buf[i];
        s->times[s->used++]=ms;
        if (ends_with(s,"INTERSIL") || ends_with(s,"Set Vddr ") ||
            ends_with(s,"Set Vcore ") || ends_with(s,"Set DDR at ")) {
            if (ends_with(s,"INTERSIL")) s->setup++;
            s->ddr.present=s->core.present=0;
        }
        observe_word(s,"ISL Vddr out ",&s->ddr);
        observe_word(s,"ISL Vcore out ",&s->core);
    }
}
#endif
