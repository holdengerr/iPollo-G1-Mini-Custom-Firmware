#include "receiver.h"
#include <assert.h>
static bool deliver(void *ctx,enum rx_kind kind,const uint8_t *b,size_t n){
    (void)b; (void)n;
    ++*(unsigned *)ctx;
    return kind==RX_THERMAL;
}
static void check(unsigned size,unsigned age,bool ok){
    struct receiver r;
    unsigned count=0;
    assert(rx_init(&r,1,1,100,deliver,&count));
    r.a4=true;
    unsigned sample=1025-age;
    uint8_t p[28]={0xd5,0x77,size==28?3:1,1,0,0,0,1,0,0,0,2,
                   0,0,sample>>8,sample,0,0,4,1,0x16,0x18,0,0,0,1};
    unsigned crc=gl_crc(p+2,size-4);
    p[size-2]=crc>>8; p[size-1]=crc;
    for(unsigned i=0;i<size;i++) assert(rx_byte(&r,p[i],2)==(ok||i+1<size));
    assert(r.failed==!ok && count==ok);
    if(!ok) assert(!rx_tick(&r,3));
}
int main(void){
    check(24,999,true); check(24,1000,ORIGINAL);
    check(28,995,true); check(28,996,ORIGINAL);
}
