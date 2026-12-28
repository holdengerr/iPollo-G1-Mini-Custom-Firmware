#include "tagged.h"
#include "capture.h"
#include "freshness.h"
#include <assert.h>

int main(void)
{
    assert(g1_first_bracket(900,1000,1018,1019));
    assert(!g1_first_bracket(900,1000,1018,1020));
    assert(!g1_first_bracket(900,900,901,902));
    assert(!g1_first_bracket(900,1000,999,1001));
    assert(!g1_first_bracket(900,1000,1002,1001));
    assert(!g1_ram_pair(2000,1000,1999,0x1501,0x1502));
    assert(!g1_ram_pair(2000,1998,1998,0x1501,0x1502));
    assert(!g1_ram_pair(2000,1998,1997,0x1501,0x1501));
    assert(!g1_ram_pair(2000,1998,2001,0x1501,0x1501));
    assert(!g1_ram_pair(2000,1998,1999,0x1501,0x15a1));
    assert(!g1_ram_pair(2000,1998,1999,0x1501,0x1951));
    assert(g1_ram_pair(2000,1001,1001,0x1501,0x1501));
    struct g1_tags log = {0};
    struct g1_tag a = {1000, 1014, 1019, 7, 8192};
    struct g1_tag b = {1402, 1403, 1403, 10, 12437};
    assert(g1_tag_append(&log, 1, a));
    assert(g1_tag_append(&log, 2, b));
    assert(g1_tag_export(stdout, &log));
    assert(!g1_tag_append(&log, 2, b));
    assert(!g1_tag_append(&log, 3, (struct g1_tag){1800,1800,1801,11,14400}));
    log = (struct g1_tags){0};
    a.checked++;
    assert(!g1_tag_append(&log, 1, a));
    log = (struct g1_tags){0};
    for (unsigned i=1; i<=G1_TAG_CAP; ++i)
        assert(g1_tag_append(&log, i, (struct g1_tag){i,i,i,i,i}));
    assert(!g1_tag_append(&log, 193, (struct g1_tag){193,193,193,193,193}));
    struct temperatures stream = {0};
    assert(note_temperature(&stream,1,0,1,112,114));
    assert(note_temperature(&stream,1,0,1,112,118));
    assert(note_temperature(&stream,2,16,65,513,518));
    FILE *out = tmpfile();
    assert(out && temperature_summary(out,&stream,2,2));
    assert(stream.count==2 && !temperature_summary(out,&stream,3,2));
    assert(!note_temperature(&stream,4,80,129,921,923));
    assert(!temperature_summary(out,&stream,2,2));
    assert(fclose(out)==0);
    return 0;
}
