#include "sense.h"
__attribute__((section(".seam.sense"),aligned(4)))
volatile struct sense_slot g1_sense_ram;

static inline void sense_order(void)
{
#ifdef ASYNC_HOSTED
    __asm__ volatile("" ::: "memory");
#else
    __asm__ volatile("fence iorw,iorw" ::: "memory");
#endif
}

/* Run once after the calibrated boot front end. Session is fixed in this
 * offline link. Production needs nonreuse and independent reset evidence. */
void sense_begin(void)
{
    volatile struct sense_slot *p=&g1_sense_ram;
    p->session=0;
    sense_order();
    p->seq=0;
    p->inverse=0;
    p->packed=0;
    p->phase=0;
    p->commands=0;
    sense_order();
    p->session=GL_SESSION;
    sense_order();
}

static uint16_t sense_start_adc(unsigned phase)
{
    volatile struct sense_slot *p=&g1_sense_ram;
    uint32_t prev=p->seq;
    if (p->session!=GL_SESSION || (prev&1u) || prev>=UINT32_MAX-1 ||
        !phase || phase>S_PARK || phase<p->phase ||
        (prev && (p->inverse!=~prev || !p->phase))) {
        p->session=0;
        sense_order();
        return 0;
    }
    p->seq=prev+1;
    sense_order(); /* Must be visible BEFORE the ADC starts. */
    return sensor1();
}

static bool sense_invalid(void)
{
    g1_sense_ram.session=0;
    sense_order();
    return false;
}

static bool sense_commit(unsigned phase,uint16_t reading)
{
    volatile struct sense_slot *p=&g1_sense_ram;
    uint32_t pending=p->seq;
    if (p->session!=GL_SESSION || !(pending&1) || pending==UINT32_MAX ||
        !sense_valid(reading) || p->commands>>31) return sense_invalid();
    uint32_t code=reading;
    p->packed=code|((~code)<<16);
    p->phase=phase;
    p->inverse=~(pending+1);
    sense_order();
    p->seq=pending+1;
    sense_order();
    return true;
}

bool sense_pre(void)
{
    uint16_t code=sense_start_adc(S_PRE);
    /* Require the clear side of hysteresis before host admission. */
    return code<0x1650u ? sense_commit(S_PRE,code) : sense_invalid();
}

bool sense_request(uint32_t word)
{
    volatile struct sense_slot *p=&g1_sense_ram;
    uint32_t n=p->commands;
    if (!word) return true;
    if (p->session!=GL_SESSION || n>=0x7fffffffu || word!=CORE_READ_COMMAND) {
        p->commands=n|0x80000000u;
        sense_order();
        return false;
    }
    p->commands=n+1;
    sense_order();
    return true;
}
