/* Stand-in regulator and G22 for the attended rail test. Generated from g1ctl_v9_rail.c by the build. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
enum pm_result { PM_OK, PM_BAD };
enum { TICKS, CORE_MV = 1060 };
static struct { uint8_t page, cfg, op[2]; bool dies, dead, drift; int sticky; double t; uint32_t ticks; } m;
static int port; static bool stopping;
static bool on(int i) { return m.cfg == 0x16 || (m.cfg == 0x1e && m.op[i] == 0x80); }
static void step(void) { if (m.dies && !on(1)) m.dead = true; }
static double now(void) { return m.t; }
static int usleep(unsigned u) { m.t += u / 1e6; if (!m.dead) m.ticks += u / 1000; return 0; }
static const char *pm_name(enum pm_result r) { return r ? "bad" : "ok"; }
static bool regulator_own(void) { return true; }
static int pm_open(int *p) { (void)p; return PM_OK; }
static bool rd(uint32_t a, uint32_t *v) { (void)a; *v = m.ticks; return !m.dead; }
static bool page(uint8_t n) { m.t += .1; if (m.dead) return false; m.page = n; return true; }
static enum pm_result put_reg(uint8_t c, const uint8_t *d, unsigned n) { (void)n; m.t += .05; if (m.dead) return PM_BAD;
    if (c == 1) { for (int i = 0; i < 2; i++) if (m.page == i || m.page == 0xff) m.op[i] = *d; } else if (c == 2) m.cfg = *d; step(); return PM_OK; }
static enum pm_result word(uint8_t c, unsigned n, uint32_t *v) { (void)n; m.t += .05; if (m.dead) return PM_BAD; const int i = m.page & 1;
    *v = c == 1 ? m.op[i] : c == 2 ? m.cfg : c == 0x8b ? (on(i) || m.sticky == i + 1 ? (i ? 1060 : 1480) - (m.drift && m.cfg == 0x1e ? 60 : 0) : 5) : 0; return PM_OK; }
static bool reg1(uint8_t cmd, uint8_t want)
{
    uint32_t v = 0;
    const enum pm_result r = put_reg(cmd, &want, 1), q = word(cmd, 1, &v);
    printf("set cmd=%02x want=%02x write=%s read=%s value=%02x up=%.2f\n", cmd, want, pm_name(r), pm_name(q), v, now());
    fflush(stdout);
    return q == PM_OK && v == want;
}
static bool rail_look(const char *tag, uint8_t p, uint32_t *mv)       /* false when the G22 or the bus is gone */
{
    uint32_t t0 = 0, t1 = 0, amps = 0, status = 0;
    const bool live = rd(TICKS, &t0) && (usleep(50000), rd(TICKS, &t1)) && t1 != t0;
    const bool bus_ok = live && page(p) && word(0x8b, 2, mv) == PM_OK && word(0x8c, 2, &amps) == PM_OK && word(0x79, 2, &status) == PM_OK;
    printf("rail %s page=%u up=%.2f g22=%d bus=%d vout=%u iout_dA=%u status=%04x\n", tag, p, now(), live, bus_ok, *mv, amps, status);
    fflush(stdout);
    return bus_ok;
}
static bool near(uint32_t a, unsigned b) { return abs((int)a - (int)b) <= 25; }
static bool both(uint8_t want)       /* one write that both outputs receive, then each is read back */
{
    uint32_t v = 0;
    bool ok = page(0xff) && put_reg(0x01, &want, 1) == PM_OK;
    for (uint8_t i = 0; i < 2; i++) ok = page(i) && word(0x01, 1, &v) == PM_OK && v == want && ok;
    printf("both cmd=01 want=%02x ok=%d up=%.2f\n", want, ok, now());
    fflush(stdout);
    return ok;
}
static int rail_test(uint8_t p, int seconds)          /* output 0, 1 or 2 for both together */
{
    const unsigned target[2] = { 1480, CORE_MV };
    uint32_t v = 0, a = 0, b = 0, cfg = 0, prot = 0;
    if (!regulator_own() || pm_open(&port) != PM_OK) return 1;
    if (word(0x02, 1, &cfg) != PM_OK || cfg != 0x16 || word(0x10, 1, &prot) != PM_OK || prot) { puts("refused: unexpected configuration"); return 1; }
    if (!rail_look("before", 0, &a) || !rail_look("before", 1, &b) || !near(a, target[0]) || !near(b, target[1])) { puts("refused: rails not at baseline"); return 1; }
    bool ok = page(0) && reg1(0x01, 0x80) && page(1) && reg1(0x01, 0x80);
    ok = ok && reg1(0x02, 0x1e) && rail_look("armed", 0, &a) && rail_look("armed", 1, &b) && near(a, target[0]) && near(b, target[1]);
    if (ok && seconds) {
        ok = p == 2 ? both(0x40) : page(p) && reg1(0x01, 0x40);             /* timed soft off */
        const double end = now() + seconds;
        bool live = true;
        uint32_t v0 = 0;
        const uint8_t q = p == 2 ? 1 : p;
        if (p == 2) live = rail_look("off", 0, &v0);
        do { live = live && rail_look("off", q, &v); usleep(150000); } while (live && !stopping && now() < end);
        if (!live) for (int i = 0; i < 20 && !(live = rail_look("lost?", q, &v)); i++) usleep(500000);
        if (!live) { puts("result=G22_LOST remove 12 V for 30 s to recover"); return 3; }
        printf("rail reached=%u mV%s\n", v, p == 2 ? " core" : "");
        if (p == 2) { rail_look("off", 0, &v0); printf("rail reached=%u mV ddr\n", v0); }
        ok = (p == 2 ? both(0x80) : page(p) && reg1(0x01, 0x80)) && v < 100 && v0 < 100 && ok;
        usleep(200000);
    }
    const bool back = rail_look("on", 0, &a) && rail_look("on", 1, &b) && near(a, target[0]) && near(b, target[1]);
    /* Pin-only control first, then OPERATION back to the value found at the start of this work (00h). */
    const bool original = reg1(0x02, 0x16) && page(0) && reg1(0x01, 0x00) && page(1) && reg1(0x01, 0x00) &&
                          rail_look("after", 0, &a) && rail_look("after", 1, &b) && near(a, target[0]) && near(b, target[1]);
    printf("result=%s armed_and_switched=%d back=%d original=%d\n", ok && back && original ? "PASS" : "FAIL", ok, back, original);
    return ok && back && original ? 0 : 1;
}

static int run(uint8_t p, int s, bool dies, bool drift, int sticky) { m = (typeof(m)){ .page = 1, .cfg = 0x16, .dies = dies, .drift = drift, .sticky = sticky }; return rail_test(p, s); }
#define OK(x) do { if (!(x)) { printf("FAIL line %d\n", __LINE__); return 1; } } while (0)
static bool orig(void) { return m.cfg == 0x16 && !m.op[0] && !m.op[1]; }
int main(void)
{
    OK(run(0, 0, false, false, 0) == 0 && orig());             /* arm and disarm */
    OK(run(1, 0, false, true, 0) == 1 && orig());              /* arming moved a rail: refused, restored */
    for (uint8_t p = 0; p < 3; p++) OK(run(p, 1, false, false, 0) == 0 && orig());
    OK(run(2, 1, true, false, 0) == 3 && m.dead);              /* G22 needs the core: reported, not looped */
    OK(run(2, 1, false, false, 1) == 1 && orig());             /* DDR did not fall */
    OK(run(2, 1, false, false, 2) == 1 && orig());             /* core did not fall */
    puts("PASS rail_test");
    return 0;
}
