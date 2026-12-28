#include "images.h"
#include "loader_crc.h"

/* The two archived maps use four hex lines, with leading zeros up to
 * 16 digits. Parse exactly these fields without NUL termination. */
static bool line(struct bytes *map,uint32_t *v) {
    const unsigned char *p=map->data;
    if (map->size<3 || p[0]!='0' || p[1]!='x') return false;
    uint32_t x=0;
    size_t i=2;
    while (i<map->size && p[i]!='\r' && p[i]!='\n') {
        unsigned char c=p[i++];
        if (i>18 || x>UINT32_MAX/16) return false;
        if (c>='0' && c<='9') x=x*16+c-'0';
        else if (c>='A' && c<='F') x=x*16+10+c-'A';
        else if (c>='a' && c<='f') x=x*16+10+c-'a';
        else return false;
    }
    if (i==2 || x%4) return false;
    if (i<map->size) {
        if (p[i]=='\r') ++i;
        if (i==map->size || p[i++]!='\n') return false;
    }
    *v=x;
    map->data+=i;
    map->size-=i;
    return true;
}

static bool image(struct bytes raw,struct bytes map,bool app,
                  struct region *code,struct region *data) {
    uint32_t cs,ce,ds,de;
    if (!line(&map,&cs) || !line(&map,&ce) || !line(&map,&ds) ||
        !line(&map,&de) || map.size || cs>=ce || ds>=de ||
        (app ? de>cs : ce>ds)) return false;
    uint32_t base=app?ds:cs, end=app?ce:de;
    /* Existing write loops extend through EOF. No unverified trailing bytes. */
    if (!raw.data || raw.size!=end-base) return false;
    *code=(struct region){cs,0,{raw.data+(cs-base),ce-cs}};
    *data=(struct region){ds,0,{raw.data+(ds-base),de-ds}};
    code->crc=fw_crc_words(code->contents.data,(ce-cs)/4);
    data->crc=fw_crc_words(data->contents.data,(de-ds)/4);
    return true;
}
bool prepare_pair(const struct bundle *b,struct pair_image *out) {
    if (!out) return false;
    *out=(struct pair_image){0};
    struct pair_image pair;
    if (!image(bundle_get(b,APP),bundle_get(b,APP_MAP),true,&pair.app_code,&pair.app_data) ||
        !image(bundle_get(b,LOADER),bundle_get(b,LOADER_MAP),false,&pair.loader_code,&pair.loader_data))
        return false;
    if (pair.loader_code.address+pair.loader_code.contents.size>pair.app_data.address ||
        pair.app_code.address+pair.app_code.contents.size>pair.loader_data.address) return false;
    *out=pair;
    return true;
}

#include "owner.h"
#include <string.h>
#ifdef G1_RESTART_PIN
#include "restart_pin.h"
static bool exact(struct bytes b,const unsigned char *data,size_t n) {
    return b.data && b.size==n && !memcmp(b.data,data,n);
}
#endif
bool restart_reference_pins(struct bytes out[PARTS]) {
#ifdef G1_RESTART_PIN
    if (!out) return false;
    out[APP]=(struct bytes){pin0,sizeof pin0};
    out[APP_MAP]=(struct bytes){pin1,sizeof pin1};
    out[LOADER]=(struct bytes){pin2,sizeof pin2};
    out[LOADER_MAP]=(struct bytes){pin3,sizeof pin3};
    return true;
#else
    (void)out;
    return false;
#endif
}
bool restart_compatible(const struct bundle *b) {
#ifdef G1_RESTART_PIN
    return b && exact(bundle_get(b,APP),pin0,sizeof pin0) &&
           exact(bundle_get(b,APP_MAP),pin1,sizeof pin1) &&
           exact(bundle_get(b,LOADER),pin2,sizeof pin2) &&
           exact(bundle_get(b,LOADER_MAP),pin3,sizeof pin3);
#else
    (void)b;
    return false;
#endif
}
bool prepare_restart(const struct owner *o,const struct session_image *ref,struct restart_image *out) {
    if (!out) return false;
    *out=(struct restart_image){0};
    if (!o || !ref || !o->reviewed || !o->bound || o->power.state!=INITIALIZING ||
        o->reserved_transition!=o->power.transition || o->reserved_session!=ref->id ||
        o->highest_session!=ref->id || !restart_tag(ref->id)) return false;
    if (!restart_compatible(o->bound)) return false;
    struct bytes app=bundle_get(o->bound,APP), map=bundle_get(o->bound,APP_MAP);
    struct pair_image pair;
    if (!ref->app.data || !ref->map.data || !app.data || !map.data ||
        app.size!=ref->app.size || map.size!=ref->map.size ||
        memcmp(app.data,ref->app.data,app.size) || memcmp(map.data,ref->map.data,map.size) ||
        !prepare_pair(o->bound,&pair) || pair.app_data.address!=0x3000 ||
        pair.app_data.contents.size!=4 || pair.app_code.address!=0x10000 ||
        pair.loader_code.address!=0x1000 || pair.loader_data.address!=0x1f000 ||
        pair.loader_data.contents.size!=4 ||
        memcmp(pair.app_data.contents.data,"\xe2\x19\xb0\x41",4)) return false;
    for (unsigned i=0;i<4;i++) out->word[i]=(unsigned char)(ref->id>>(8*i));
    pair.app_data.contents=(struct bytes){out->word,4};
    pair.app_data.crc=fw_crc_words(out->word,1);
    out->pair=pair;
    return true;
}
