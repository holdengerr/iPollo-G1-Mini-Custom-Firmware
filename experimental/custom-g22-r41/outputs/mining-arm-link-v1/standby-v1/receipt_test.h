#include "transfer.h"
struct mock_receipt { uint32_t id,crc; unsigned index; };
static bool read_receipt(void *ctx,uint32_t address,uint32_t *value) {
    struct mock_receipt *r=ctx;
    const uint32_t values[]={r->id,REGION_0,r->crc,REGION_2,REGION_3,r->id};
    assert(r->index<6 && address==(r->index==5?0x4304u:0x4304u+4*r->index));
    *value=values[r->index++];
    return true;
}
static void complete_receipt(struct loader_tx *t,uint32_t id,uint32_t crc) {
    struct mock_receipt r={id,crc,0};
    for (int i=0;i<6;i++)
        assert(tx_receipt(t,read_receipt,&r)==(i==5?TX_VERIFIED:TX_READING));
}
