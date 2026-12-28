#include "wire.h"
#include "link.h"
#include "stage_d_host_math.h"
#include <stdio.h>
#include <string.h>

/* Binary CMD00/CMD04 archive pairs. Repeated dispatches of one header
 * cannot establish which seed was active when the proof was found. */
static bool match(FILE *jobs,const uint8_t *proof,uint8_t header[238])
{
    uint8_t work[TW_WORK],copy[TW_WORK];
    if(fseek(jobs,0,SEEK_SET)) return false;
    bool found=false;
    for (;;) {
        size_t n=fread(work,1,sizeof work,jobs);
        if(!n && feof(jobs) && !ferror(jobs)) return found;
        if(n!=sizeof work || !gl_inner(work,n) ||
           !tw_work(copy,work+4,work+242,(work[244]>>4)&3u) ||
           memcmp(copy,work,n)) return false;
        if(!g1_stage_d_cycle(copy,proof)) continue;
        if(found && memcmp(header,copy+4,238)) return false;
        memcpy(header,copy+4,238);
        found=true;
    }
}

int archive_verify(const char *workpath,const char *proofpath)
{
    if(!workpath || !proofpath) return 64;
    FILE *jobs=fopen(workpath,"rb"),*proofs=fopen(proofpath,"rb");
    int rc=66;
    struct tw_rx rx={0};
    uint8_t first[238],header[238],raw[TW_PROOF];
    bool distinct=false;
    if(!jobs || !proofs) goto done;
    rc=65;
    for (;;) {
        size_t n=fread(raw,1,sizeof raw,proofs);
        if(!n && feof(proofs) && !ferror(proofs)) break;
        if(n!=sizeof raw) goto done;
        struct tw_frame f;
        for(size_t i=0;i<n;i++)
            if(tw_feed(&rx,raw[i],1,&f)!=(i+1==n)) goto done;
        if(f.type!=4 || f.len!=n || rx.used || rx.crc_bad || rx.discarded ||
           !gl_inner(f.bytes,n) || !match(jobs,f.bytes,header)) goto done;
        if(rx.valid==1) memcpy(first,header,sizeof first);
        else if(memcmp(first,header,sizeof first)) distinct=true;
    }
    if(rx.valid) rc=0;
done:
    if(jobs && fclose(jobs)) rc=65;
    if(proofs && fclose(proofs)) rc=65;
    if(!rc) printf("{\"verified_frames\":%llu,\"multiple_headers\":%s,\"pool_acceptance\":null}\n",
                   (unsigned long long)rx.valid,distinct?"true":"false");
    return rc;
}
