#include "bank_wait.h"
#include <assert.h>

int main(void)
{
    for (unsigned left=0; left<=10; ++left) {
        uint32_t start=UINT32_MAX-left,prior=0;
        for (unsigned t=0; t<10; ++t)
            assert(bank_progress(start,start+t,&prior,10)==BANK_WAIT);
        assert(bank_progress(start,start+10,&prior,10)==BANK_DONE);
    }
    uint32_t prior=0;
    assert(bank_progress(100,99,&prior,10)==BANK_INVALID);
    assert(bank_progress(100,0,&prior,10)==BANK_INVALID);
    assert(bank_progress(100,100+UINT32_C(0x80000000),&prior,10)==BANK_INVALID);
    assert(bank_progress(100,104,&prior,10)==BANK_WAIT);
    assert(bank_progress(100,104,&prior,10)==BANK_WAIT);
    assert(bank_progress(100,103,&prior,10)==BANK_INVALID);
    assert(bank_progress(100,110,&prior,10)==BANK_DONE);
    return 0;
}
