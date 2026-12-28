#define _POSIX_C_SOURCE 200809L
/* Only bootstrap callbacks and ADC arithmetic. No target peripheral access. */
#include "bootstrap.h"
enum { CLOCK_PRIMARY_SCALAR=0x40000108u, CLOCK_SECONDARY_SCALAR=0x40000120u,
       ADC0=0x41200000u, ADC1=0x41200020u };
#include "sense.h"
#include "firmware.h"
#ifdef ADC_RV32_TEST
/* Linux user-mode QEMU only. Report assertion line as exit status. */
__attribute__((noreturn)) static void finish(int code) {
    register int status __asm__("a0")=code;
    register int syscall __asm__("a7")=93;
    __asm__ volatile("ecall" :: "r"(status),"r"(syscall) : "memory");
    __builtin_unreachable();
}
#define assert(x) do { if (!(x)) finish(__LINE__); } while (0)
#define printf(...) ((void)0)
#define puts(...) ((void)0)
#else
#include <stdio.h>
#include <assert.h>
#endif
/* Use the source publication path with a fixture session. The separate
 * whole-application link checks the actual restart entry and RAM layout. */
#ifndef ADC_RV32_TEST
#define ASYNC_HOSTED
#endif
#define GL_SESSION 0xa5000031u
enum { CORE_READ_COMMAND=0xc0018b02u };
static uint16_t sensor1(void) { return g1_sample_sensor1_bcd(); }
#include "sense.inc"
static uint32_t baseline,raw[2],live,primary,secondary;
static uint32_t control[2];
static bool failed;
static unsigned trim_calls;
static uint8_t correction;
uint8_t mcu_read8(uint32_t a) { return a==0x6feb ? correction:0; }
uint32_t mcu_read32(uint32_t a) { return a==0x6fe0?baseline:live; }
void mcu_write32(uint32_t a,uint32_t v) {
    if (a==ADC0 || a==ADC1) control[a==ADC1]=v;
}
void g1_spin_delay(uint32_t v) { (void)v; }
static uint32_t get(void *ctx,uint32_t a) {
    (void)ctx;
    if (a==CLOCK_PRIMARY_SCALAR) return primary;
    if (a==CLOCK_SECONDARY_SCALAR) return secondary;
    assert(a==ADC0+16 || a==ADC1+16);
    return raw[a==ADC1+16];
}
static void put(void *ctx,uint32_t a,uint32_t v) {
    (void)ctx;
    mcu_write32(a,v);
    if (a==CLOCK_PRIMARY_SCALAR) primary=v;
    if (a==CLOCK_SECONDARY_SCALAR) secondary=v;
}
static bool write_reg(void *c,uint8_t a,uint8_t cmd,const uint8_t *v,unsigned n) {
    (void)c;(void)a;(void)cmd;(void)v;(void)n;
    return true;
}
static bool read_reg(void *c,uint8_t a,uint8_t cmd,uint8_t *v,unsigned n) {
    (void)c;
    static unsigned page;
    if (a==0xc0 && cmd==0x40 && n==2) {
        uint16_t limit=page++%2?0x578:0x708;
        v[0]=limit&255; v[1]=limit>>8;
    } else if (a==0xa0 && cmd==0 && n==4) {
        ++trim_calls;
        if (failed) return false;
        v[0]=v[1]=v[2]=0; v[3]=correction;
    } else { assert(a==0xa0 && n==1 && (cmd==4 || cmd==5)); v[0]=1; }
    return true;
}
static void wait_count(void *ctx,unsigned n) { (void)ctx;(void)n; }
static enum boot_result boot(void) {
    struct boot_io io={NULL,get,put,read_reg,write_reg,wait_count};
    struct boot_observation o={0};
    trim_calls=0;
    enum boot_result result=full_bootstrap_rails_clocks_adc(&io,&o);
    baseline=o.adc_baseline;
    return result;
}
#if defined(CANDIDATE) && !defined(ADC_RV32_TEST)
/* Feed the candidate's live slot to the deployed-format host decoder.
 * Only pointer and data operations are redirected to local RAM. */
#include <unistd.h>
static unsigned index_word,cut,transfers,endpoint;
static ssize_t select_word(int fd,const void *buf,size_t n) {
    const uint8_t *a=buf;
    assert(fd==91 && n==4 && !a[0] && !a[1] && a[2]==0x4c &&
           a[3]>=0xe8 && a[3]<=0xfc && !(a[3]&3));
    index_word=(a[3]-0xe8)/4;
    return 4;
}
static ssize_t read_word(int fd,void *buf,size_t n) {
    assert(fd==91 && n==4 && transfers<14);
    if (transfers++==cut) {
        live=endpoint;
        assert(!sense_pre() && !g1_sense_ram.session);
    }
    const volatile struct sense_slot *p=&g1_sense_ram;
    uint32_t words[]={p->session,p->seq,p->inverse,p->packed,p->phase,p->commands};
    for (unsigned i=0;i<4;i++) ((uint8_t *)buf)[i]=words[index_word]>>(24-8*i);
    return 4;
}
#define write select_word
#define read read_word
#include "../campaign-sense-host-v2/sense_host.c"
#undef read
#undef write
static enum g1_sense_result observe_slot(struct g1_sense *s,unsigned at) {
    transfers=0;
    cut=at;
    return g1_sense_take(s,91,77,GL_SESSION,UINT64_MAX);
}
static void check_publication(unsigned saturated) {
    unsigned lost=0,order=0;
    endpoint=saturated;
    for (unsigned at=0;at<14;at++) {
        struct g1_sense s={0};
        live=840;
        sense_begin();
        assert(sense_pre() && observe_slot(&s,14)==G1_SENSE_PRIME);
        assert(sense_pre() && observe_slot(&s,14)==G1_SENSE_READY);
        uint64_t floor=s.floor_ns,stable=s.stable_ns;
        uint32_t packed=g1_sense_ram.packed;
        enum g1_sense_result r=observe_slot(&s,at);
        assert(s.floor_ns==floor && s.stable_ns==stable && s.seq==4 &&
               s.bcd==(uint16_t)packed && g1_sense_ram.packed==packed);
        assert(r==G1_SENSE_FAULT && s.failed);
        if (at==1 || at==8) {
            assert(s.reason==G1_SENSE_IDENTITY);
            lost++;
        } else {
            assert(s.reason==G1_SENSE_ORDER);
            order++;
        }
        assert(observe_slot(&s,14)==G1_SENSE_FAULT && !transfers && s.floor_ns==floor);
    }
    printf("endpoint %u: %u identity faults, %u sequence faults\n",endpoint,lost,order);
}
#endif
int main(void) {
    raw[0]=raw[1]=512;
    failed=true;
    assert(boot()==BOOT_ADC_READ && trim_calls==3);
    failed=false;
    assert(boot()==BOOT_OK && trim_calls==1 && !baseline);
    correction=81;
    assert(boot()==BOOT_ADC_READ);
    correction=0; raw[0]=511; raw[1]=515; live=840;
    assert(boot()==BOOT_OK && baseline==8);
    uint16_t normal=g1_sample_sensor1_bcd();
    assert(normal==0x1543 && sense_valid(normal));
    sense_begin();
    assert(sense_pre() && g1_sense_ram.session==GL_SESSION &&
           g1_sense_ram.seq==2 && g1_sense_ram.inverse==~2u &&
           g1_sense_ram.phase==S_PRE && g1_sense_ram.packed==0xeabc1543u);
    printf("ordinary input baseline=%u packed=%04x\n",baseline,normal);
    raw[0]=512;
    correction=3;
    raw[1]=live=0;
    enum boot_result r=boot();
#ifdef CANDIDATE
    assert(r==BOOT_ADC_READ);
    for (unsigned i=0;i<2;i++) for (unsigned j=0;j<2;j++) {
        raw[0]=raw[1]=512;
        raw[i]=j?1023:0;
        control[i]=0;
        assert(boot()==BOOT_ADC_READ && control[i]==5 && !trim_calls);
    }
    raw[0]=raw[1]=512;
    assert(boot()==BOOT_OK);
    for (unsigned i=0;i<2;i++) {
        live=840;
        sense_begin();
        assert(sense_pre());
        uint32_t prior=g1_sense_ram.packed;
        live=i?1023:0;
        assert(!sense_pre() && !g1_sense_ram.session && !g1_sense_ram.seq &&
               g1_sense_ram.packed==prior && g1_sense_ram.inverse==~2u);
        live=840;
        assert(!sense_pre() && !g1_sense_ram.session && !g1_sense_ram.seq);
        live=i?1023:0;
        control[0]=control[1]=0;
        assert(g1_sample_sensor0_bcd()==UINT16_MAX && g1_sample_sensor1_bcd()==UINT16_MAX);
        assert(control[0]==5 && control[1]==5 && !sense_valid(UINT16_MAX));
    }
    live=840;
    assert(sense_valid(g1_sample_sensor1_bcd()));
#ifndef ADC_RV32_TEST
    check_publication(0);
    check_publication(1023);
#endif
    puts("candidate rejected both endpoints during calibration and runtime");
#else
    assert(r==BOOT_OK);
    uint16_t code=g1_sample_sensor1_bcd();
    printf("stuck zero channel 1: baseline=%08x packed=%04x pre=%d\n",baseline,code,
           sense_valid(code) && code<0x1650);
    sense_begin();
    assert(sense_pre() && g1_sense_ram.seq==2 && (g1_sense_ram.packed&0xffffu)==code);
    assert(code==0x0299 && sense_valid(code) && code<0x1650);
#endif
    return 0;
}
#ifdef ADC_RV32_TEST
void _start(void) { finish(main()); }
#endif
