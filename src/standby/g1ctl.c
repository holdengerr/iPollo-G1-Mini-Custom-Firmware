/* G1 Mini standby and regulator control. Runs on the miner. Needs the mining service stopped
 * for every command except "status".  See ../README.md. */
#define _GNU_SOURCE
#include "pmbus.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

enum { GATE_A = 0x40000100, GATE_B = 0x40000118, HELD = 0x10001, RUNNING = 0x10000,
       START = 0x41000000, PROGRESS = 0x41000030, PORT = 0x4f000004, MAILBOX = 0x4f000268,
       APP_CRC = 0x4f000200, TICKS = 0x3de4, RAIL_TICKS = 0x3df4, WATCHDOG = 0x6dd8, GOVERNOR = 0x6dec, STATUS_WORD = 0x6fd0, STATUS_DELAY = 0x6dd4 };
static const uint32_t apps[] = { 0xffbefa6b, 0x6028d0e0 };   /* RAM addresses are valid only for these images */

static int bus = -1, lock = -1;
static volatile sig_atomic_t stopping;
static void on_signal(int s) { (void)s; stopping = 1; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

static bool rd1(uint32_t a, uint32_t *v)
{
    uint8_t p[4] = { a >> 24, a >> 16, a >> 8, a }, d[4];
    if (write(bus, p, 4) != 4 || read(bus, d, 4) != 4) return false;
    *v = (uint32_t)d[0] << 24 | (uint32_t)d[1] << 16 | (uint32_t)d[2] << 8 | d[3];
    return true;
}
static bool rd(uint32_t a, uint32_t *v) { for (int i = 0; i < 3; i++) { if (rd1(a, v)) return true; usleep(2000); } return false; }
static unsigned long writes, write_errors;
/* The bridge often reports ENXIO for a write that did land, so callers must check the effect. */
static bool wr1(uint32_t a, uint32_t v)
{
    uint8_t d[8] = { a >> 24, a >> 16, a >> 8, a, v >> 24, v >> 16, v >> 8, v };
    writes++;
    ssize_t n = write(bus, d, 8);
    if (n == 8) return true;
    write_errors++;
    return n < 0 && errno == ENXIO;
}
static bool set(uint32_t a, uint32_t v)          /* idempotent values only */
{
    uint32_t x;
    for (int i = 0; i < 5; i++) { wr1(a, v); if (rd(a, &x) && x == v) return true; usleep(3000); }
    fprintf(stderr, "write not confirmed at %08x\n", a);
    return false;
}
static void take(void) { flock(lock, LOCK_EX); }
static void drop(void) { flock(lock, LOCK_UN); }
static bool link_open(void)
{
    lock = open("/tmp/g1m-mcu-i2c.lock", O_CREAT | O_RDWR | O_CLOEXEC, 0660);
    bus = open("/dev/i2c-0", O_RDWR | O_CLOEXEC);
    return lock >= 0 && bus >= 0 && !ioctl(bus, 0x0703, 0x7e);
}
static bool known_app(void)
{
    uint32_t v;
    if (!rd(APP_CRC, &v)) { fprintf(stderr, "G22 does not answer\n"); return false; }
    for (unsigned i = 0; i < sizeof apps / sizeof *apps; i++) if (v == apps[i]) return true;
    fprintf(stderr, "unknown G22 application %08x\n", v);
    return false;
}

struct state { uint32_t a, b, start, progress, governor, watchdog, ticks, rail; bool ok; };
static struct state look(void)
{
    struct state s = { .ok = true };
    take();
    s.ok = rd(GATE_A, &s.a) && rd(GATE_B, &s.b) && rd(START, &s.start) && rd(PROGRESS, &s.progress) &&
           rd(GOVERNOR, &s.governor) && rd(WATCHDOG, &s.watchdog) && rd(TICKS, &s.ticks) && rd(RAIL_TICKS, &s.rail);
    drop();
    return s;
}
static void show(const char *tag, struct state s)
{
    printf("%s up=%.2f ok=%d gates=%x/%x start=%x progress=%u governor=%u watchdog=%u ticks=%u rail=%u\n",
           tag, now(), s.ok, s.a, s.b, s.start, s.progress, s.governor, s.watchdog, s.ticks, s.rail);
    fflush(stdout);
}
/* Disarm both restart timers, then hold both clocks. A foreground pass already in progress can undo any
 * of these once, so the whole set is confirmed again after it must have finished. */
static bool hold(void)
{
    bool ok = false;
    for (int i = 0; i < 6 && !ok; i++) {
        take();
        ok = set(GOVERNOR, 0) && set(WATCHDOG, 0) && set(GATE_A, HELD) && set(GATE_B, HELD);
        drop();
        usleep(400000);
        const struct state s = look();
        ok = ok && s.ok && !s.governor && !s.watchdog && s.a == HELD && s.b == HELD;
    }
    return ok;
}
static bool uart_unowned(void)
{
    return system("for f in /proc/[0-9]*/fd/*; do [ \"$(readlink $f 2>/dev/null)\" = /dev/ttyS1 ] && exit 1; done; exit 0") == 0;
}

/* ---- regulator ---- */
static bool port_get(void *c, uint32_t *v) { (void)c; return rd(PORT, v); }
static bool port_put(void *c, uint32_t v) { (void)c; return wr1(PORT, v); }
static struct port port = { port_get, port_put, 0, 0, 0 };
static unsigned long bus_retries;

static bool regulator_own(void)
{
    uint32_t v;
    for (int i = 0; i < 5; i++) {
        if (!set(RAIL_TICKS, 0)) return false;       /* stops the firmware's own rail step */
        usleep(500000);
        if (rd(RAIL_TICKS, &v) && !v && rd(MAILBOX, &v) && !v) {
            struct sched_param p = { .sched_priority = 20 };
            sched_setscheduler(0, SCHED_FIFO, &p);
            return true;
        }
    }
    fprintf(stderr, "firmware rail step or mailbox still active\n");
    return false;
}
static enum pm_result word_once(uint8_t cmd, unsigned n, uint32_t *v)
{
    uint8_t b[4] = { 0 };
    const enum pm_result r = n == 4 ? pm_block(&port, 0xc0, cmd, b, 4) : pm_read(&port, 0xc0, cmd, b, n);
    *v = b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
    return r;
}
/* Reads change nothing, so a failed one is repeated. The value is still only taken from a verified read. */
static enum pm_result word(uint8_t cmd, unsigned n, uint32_t *v)
{
    enum pm_result r = word_once(cmd, n, v);
    for (int i = 0; r != PM_OK && i < 3; i++) {
        printf("bus retry cmd=%02x result=%s up=%.2f\n", cmd, pm_name(r), now());
        bus_retries++;
        usleep(50000);
        pm_open(&port);
        r = word_once(cmd, n, v);
    }
    return r;
}
static bool page(uint8_t n)
{
    uint32_t v;
    enum pm_result r = pm_write(&port, 0xc0, 0x00, &n, 1);
    if (r == PM_OK) r = word(0x00, 1, &v);
    if (r == PM_OK && v == n) return true;
    printf("page=%u failed result=%s\n", n, pm_name(r));
    return false;
}
static const struct reg { uint8_t cmd, n; const char *name; } global[] = {
    {0x98,1,"PMBUS_REVISION"}, {0xad,4,"IC_DEVICE_ID"}, {0xae,4,"IC_DEVICE_REV"}, {0x02,1,"ON_OFF_CONFIG"}, {0x10,1,"WRITE_PROTECT"},
    {0x20,1,"VOUT_MODE"}, {0x79,2,"STATUS_WORD"}, {0x7c,1,"STATUS_INPUT"}, {0x7d,1,"STATUS_TEMPERATURE"},
    {0x7e,1,"STATUS_CML"}, {0x80,1,"STATUS_MFR"}, {0x88,2,"READ_VIN"}, {0x89,2,"READ_IIN"}, {0x97,2,"READ_PIN"} },
  paged[] = { {0x01,1,"OPERATION"}, {0x21,2,"VOUT_COMMAND"}, {0x24,2,"VOUT_MAX"}, {0x2b,2,"VOUT_MIN"}, {0x40,2,"VOUT_OV_FAULT_LIMIT"}, {0x44,2,"VOUT_UV_FAULT_LIMIT"},
    {0x60,2,"TON_DELAY"}, {0x61,2,"TON_RISE"}, {0x64,2,"TOFF_DELAY"}, {0x65,2,"TOFF_FALL"}, {0x7a,1,"STATUS_VOUT"},
    {0x7b,1,"STATUS_IOUT"}, {0x8b,2,"READ_VOUT"}, {0x8c,2,"READ_IOUT"}, {0x8d,2,"READ_TEMPERATURE"}, {0x96,2,"READ_POUT"} };
static void dump(const char *where, const struct reg *r, unsigned n)
{
    for (unsigned i = 0; i < n && !stopping; i++) {
        uint32_t v = 0;
        const double t0 = now();
        const enum pm_result e = word(r[i].cmd, r[i].n, &v);
        printf("reg page=%s cmd=%02x name=%s result=%s", where, r[i].cmd, r[i].name, pm_name(e));
        if (e == PM_OK) printf(" raw=%0*x dec=%d", r[i].n * 2, v, r[i].n == 2 ? (int16_t)v : (int)v);
        printf(" t0=%.3f ms=%.0f\n", t0, (now() - t0) * 1e3);
        fflush(stdout);
    }
}
static int survey(bool with_pages)
{
    uint32_t v = 0, original = 0;
    if (!regulator_own()) return 1;
    enum pm_result r = pm_open(&port);
    printf("bus open=%s base=%08x\n", pm_name(r), port.base);
    if (r != PM_OK) return 1;
    r = word(0x98, 1, &v);
    printf("liveness result=%s value=%02x\n", pm_name(r), v);
    if (r != PM_OK || v != 0x33) return 1;
    r = word(0x00, 1, &original);
    printf("page now result=%s value=%02x\n", pm_name(r), original);
    dump("global", global, sizeof global / sizeof *global);
    if (r != PM_OK || original > 1) return 1;
    if (!with_pages) { dump(original ? "1" : "0", paged, sizeof paged / sizeof *paged); return 0; }
    for (uint8_t p = 0; p < 2; p++) if (page(p)) dump(p ? "1" : "0", paged, sizeof paged / sizeof *paged);
    return page((uint8_t)original) ? 0 : 1;
}

/* Sensor codes are uncalibrated packed decimal, not degrees. Higher is hotter. */
static int code(unsigned bcd) { return (int)((bcd >> 12 & 15) * 1000 + (bcd >> 8 & 15) * 100 + (bcd >> 4 & 15) * 10 + (bcd & 15)); }

/* ---- core voltage ----
 * Live target changes on page 1 only, inside [floor, 1060] mV, in small steps. Each step needs an exact
 * readback, a clean status word, a running G22 and held clocks. Anything else returns to 1060 mV.
 * Nothing is stored in the regulator. An undervoltage trip would latch the output off, so the limit is read first. */
enum { CORE_MV = 1060, CORE_MIN = 600,
       CML = 0x0002 };   /* latched by any interrupted bus transaction. Says nothing about power, so it is reported, not fatal */
static enum pm_result core_set(unsigned mv)
{
    const uint8_t b[2] = { (uint8_t)mv, (uint8_t)(mv >> 8) };
    uint32_t v;
    enum pm_result r = word(0x00, 1, &v);
    if (r != PM_OK) return r;
    if (v != 1 || mv < CORE_MIN || mv > CORE_MV) return PM_LENGTH;
    for (int i = 0; i < 3; i++) {                /* same page, same target: safe to repeat */
        r = pm_write(&port, 0xc0, 0x21, b, 2);
        if (r != PM_OK) { bus_retries++; usleep(50000); pm_open(&port); }
        const enum pm_result q = word(0x21, 2, &v);
        if (q != PM_OK) return q;
        if (v == mv) return PM_OK;
    }
    return r == PM_OK ? PM_NACK_DATA : r;
}
static bool core_check(unsigned mv, const char *tag)
{
    uint32_t vout = 0, iout = 0, pout = 0, status = 0, temp = 0, t0 = 0, t1 = 0, a = 0, b = 0, first = 0, clock = 0;
    const enum pm_result r[] = { word(0x8b, 2, &vout), word(0x8c, 2, &iout), word(0x96, 2, &pout),
                                 word(0x79, 2, &status), word(0x8d, 2, &temp) };
    bool ok = true;
    for (unsigned i = 0; i < sizeof r / sizeof *r; i++) ok = ok && r[i] == PM_OK;
    const bool link = rd(TICKS, &t0) && (usleep(200000), rd(TICKS, &t1)) && rd(GATE_A, &a) && rd(GATE_B, &b) &&
                      rd(STATUS_WORD, &first) && rd(0x40000108, &clock);
    const bool alive = link && t1 - t0 >= 150 && t1 - t0 <= 400;
    ok = ok && alive && a == HELD && b == HELD && !(status & 0xffff & ~CML) && abs((int)vout - (int)mv) <= 15;
    printf("core %s up=%.2f target=%u vout=%u iout_dA=%u pout_W=%u status=%04x vr_C=%u ticks=%u gates=%x/%x sensor1=%d ok=%d\n",
           tag, now(), mv, vout, iout, pout, status, temp, t1 - t0, a, b, code(first & 0xffff), ok);
    fflush(stdout);
    return ok;
}
static bool core_restore(unsigned from)
{
    for (int tries = 0; tries < 20; tries++) {
        unsigned mv = from;
        enum pm_result r = PM_OK;
        while (mv < CORE_MV && r == PM_OK) { mv = mv + 50 < CORE_MV ? mv + 50 : CORE_MV; r = core_set(mv); usleep(20000); }
        if (r == PM_OK) r = core_set(CORE_MV);
        if (r == PM_OK) return true;
        printf("restore retry result=%s\n", pm_name(r));
        pm_open(&port); page(1);
        usleep(100000);
    }
    return false;
}
/* Leaves the rail at the floor when stay is set and every step passed. */
static int core_down(unsigned floor, unsigned step, unsigned seconds, bool stay)
{
    uint32_t uv = 0, lowest = 0, now_mv = 0;
    if (floor < CORE_MIN || floor >= CORE_MV || step < 5 || step > 50 || !seconds || seconds > 60) return 2;
    if (!regulator_own() || pm_open(&port) != PM_OK || !page(1)) return 1;
    if (word(0x44, 2, &uv) != PM_OK || word(0x2b, 2, &lowest) != PM_OK || word(0x21, 2, &now_mv) != PM_OK) return 1;
    printf("core uv_limit=%u vout_min=%u command=%u\n", uv, lowest, now_mv);
    if (floor < uv + 50 || floor < lowest || now_mv <= floor || now_mv > CORE_MV) { puts("core refused"); return 1; }
    unsigned mv = now_mv;
    bool ok = core_check(mv, "start");
    while (ok && !stopping && mv > floor) {
        mv = mv - floor > step ? mv - step : floor;
        const enum pm_result r = core_set(mv);
        if (r != PM_OK) { printf("core set %u result=%s\n", mv, pm_name(r)); ok = false; break; }
        for (unsigned i = 0; ok && !stopping && i < seconds; i++) { usleep(800000); if (i == 0 || i + 1 == seconds) ok = core_check(mv, "step"); }
    }
    if (ok && !stopping && stay) { puts("core stays"); return 0; }
    const bool back = core_restore(mv - (step < mv ? step : 0) > CORE_MIN ? mv - step : CORE_MIN);
    sleep(1);
    const bool good = core_check(CORE_MV, "restored");
    printf("core restored=%d verified=%d\n", back, good);
    return ok && back && good ? 0 : 1;
}

/* ---- monitor ---- */
static uint16_t crc16(const uint8_t *p, int n)
{
    uint16_t c = 0;
    while (n--) { c ^= (uint16_t)(*p++ << 8); for (int i = 0; i < 8; i++) c = (uint16_t)(c & 0x8000 ? c << 1 ^ 0x1021 : c << 1); }
    return c;
}
static void first_line(const char *path, char *out, size_t n)
{
    FILE *f = fopen(path, "r");
    if (!f || !fgets(out, (int)n, f)) snprintf(out, n, "-");
    if (f) fclose(f);
    out[strcspn(out, "\n")] = 0;
}
/* Logs one row per second. Holds compute again if anything releases it, and counts that. */
static int monitor(int seconds, bool keep_held)
{
    const int tty = open("/dev/ttyS1", O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    struct termios t;
    if (tty < 0 || ioctl(tty, TIOCEXCL) || tcgetattr(tty, &t)) { perror("ttyS1"); return 1; }
    cfmakeraw(&t); cfsetspeed(&t, B4000000); t.c_cflag |= CLOCAL | CREAD; t.c_cflag &= ~CRTSCTS;
    if (tcsetattr(tty, TCSANOW, &t)) { perror("speed"); return 1; }
    puts("up,epoch,ok,gate_a,gate_b,start,progress,governor,watchdog,ticks,g22_temp_bcd,g22_temp_age,frames,other_bytes,soc_mC,rehold,tach");
    uint8_t w[8] = { 0 };
    unsigned frames = 0, other = 0, reholds = 0, temp = 0;
    double seen = -1, due = now(), end = due + seconds;
    while (!stopping && now() < end) {
        uint8_t c;
        while (read(tty, &c, 1) == 1) {
            memmove(w, w + 1, 7); w[7] = c; other++;
            if (w[0] == 0xff && w[1] == 0x55 && w[2] == 3 && crc16(w + 2, 4) == (w[6] << 8 | w[7])) {
                temp = w[4] << 8 | w[5]; seen = now(); frames++; other -= 8;
            }
        }
        if (now() < due) { usleep(20000); continue; }
        due += 1;
        char soc[32], tach[96];
        first_line("/sys/class/thermal/thermal_zone0/temp", soc, sizeof soc);
        first_line("/tmp/custom-fan-rpm.txt", tach, sizeof tach);
        const struct state s = look();
        if (keep_held && s.ok && (s.a != HELD || s.b != HELD || s.governor || s.watchdog)) { reholds++; hold(); }
        printf("%.2f,%ld,%d,%x,%x,%x,%u,%u,%u,%u,%x,%.1f,%u,%u,%s,%u,%s\n", now(), (long)time(0), s.ok, s.a, s.b, s.start,
               s.progress, s.governor, s.watchdog, s.ticks, temp, seen < 0 ? -1.0 : now() - seen, frames, other, soc, reholds, tach);
        fflush(stdout);
    }
    close(tty);
    return 0;
}

/* ---- fans: vendor gpio-pwm ABI takes the integer itself. The pin drives the fan while low.
 * Zero must be the disable call: it cancels the timer and parks the pin high. A zero duty value
 * would leave the pin at whatever level it had. Enabling from there returns to a running output. ---- */
static int fan(int n, int permille)
{
    char path[32];
    snprintf(path, sizeof path, "/dev/pwm%d", n);
    const int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) { perror(path); return 1; }
    const unsigned long duty = 40UL * (unsigned long)permille;
    const int bad = duty ? ioctl(fd, 0x40044101, 40000UL) | ioctl(fd, 0x40044102, duty) | ioctl(fd, 0x40044103, 1UL)
                         : ioctl(fd, 0x40044103, 0UL);
    close(fd);
    printf("fan=%d duty=%lu/40000 up=%.2f result=%s\n", n, duty, now(), bad ? "error" : "ok");
    return bad != 0;
}


/* ---- fan plan: "seconds d1 d2 d3 d4" per line, duties in permille ----
 * Requires held compute throughout. Any fault, signal or child death returns all fans to full. */
static int plan_child(FILE *steps, int limit, int beat)
{
    static const int gpio[4] = { 17, 16, 21, 20 };
    int pin[4], duty[4] = { -1, -1, -1, -1 };
    char path[48], level[4], line[128];
    for (int i = 0; i < 4; i++) {
        snprintf(path, sizeof path, "/sys/class/gpio/gpio%d/value", gpio[i]);
        if ((pin[i] = open(path, O_RDONLY | O_CLOEXEC)) < 0) { perror(path); return 1; }
        level[i] = '?';
    }
    const int tty = open("/dev/ttyS1", O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    struct termios t;
    if (tty < 0 || ioctl(tty, TIOCEXCL) || tcgetattr(tty, &t)) { perror("ttyS1"); return 1; }
    cfmakeraw(&t); cfsetspeed(&t, B4000000); t.c_cflag |= CLOCAL | CREAD; t.c_cflag &= ~CRTSCTS;
    if (tcsetattr(tty, TCSANOW, &t)) { perror("speed"); return 1; }
    puts("up,step,d1,d2,d3,d4,hz1,hz2,hz3,hz4,polls,sensor0,age,sensor1,gates,progress");
    uint8_t w[8] = { 0 };
    int temp = 0;
    double seen = now();
    uint32_t before = 0;
    for (int step = 0; fgets(line, sizeof line, steps); step++) {
        double seconds; int d[4];
        if (sscanf(line, "%lf %d %d %d %d", &seconds, d, d + 1, d + 2, d + 3) != 5) continue;
        for (int i = 0; i < 4; i++) {
            if (d[i] < 0 || d[i] > 1000) return 1;
            if (d[i] != duty[i] && fan(i + 1, d[i])) return 1;
            duty[i] = d[i];
        }
        for (const double until = now() + seconds; now() < until;) {
            unsigned rise[4] = { 0 }, polls = 0;
            const double t0 = now();
            while (now() < t0 + 1) {
                for (int i = 0; i < 4; i++) {
                    char c;
                    if (pread(pin[i], &c, 1, 0) != 1) { perror("tach"); return 1; }
                    if (c == '1' && level[i] == '0') rise[i]++;
                    level[i] = c;
                }
                polls++;
                uint8_t c;
                while (read(tty, &c, 1) == 1) {
                    memmove(w, w + 1, 7); w[7] = c;
                    if (w[0] == 0xff && w[1] == 0x55 && w[2] == 3 && crc16(w + 2, 4) == (w[6] << 8 | w[7])) {
                        temp = code((unsigned)w[4] << 8 | w[5]);
                    }
                }
                usleep(500);
            }
            const double dt = now() - t0;
            const struct state s = look();
            uint32_t word = 0, left = 0;
            take();
            const bool have = rd(STATUS_WORD, &word) && rd(STATUS_DELAY, &left);
            drop();
            if (have && left > before) seen = now();     /* countdown reloads when both sensors are sampled */
            before = left;
            const int second = have ? code(word & 0xffff) : -1;
            printf("%.2f,%d,%d,%d,%d,%d,%.1f,%.1f,%.1f,%.1f,%u,%d,%.1f,%d,%x/%x,%u\n", now(), step, d[0], d[1], d[2], d[3],
                   rise[0] / dt, rise[1] / dt, rise[2] / dt, rise[3] / dt, polls, temp, now() - seen, second, s.a, s.b, s.progress);
            fflush(stdout);
            if (stopping) { puts("abort=signal"); return 1; }
            if (!s.ok || s.a != HELD || s.b != HELD) { puts("abort=compute_not_held"); return 1; }
            if (now() - seen > 20) { puts("abort=temperature_stale"); return 1; }
            if (temp > limit || second > limit) { puts("abort=hot"); return 1; }
            if (write(beat, "", 1) != 1) return 1;
        }
    }
    puts("plan=complete");
    return 0;
}
static int plan(const char *file, int limit)
{
    int p[2], status = 1;
    FILE *steps = fopen(file, "r");
    if (!steps || limit < 1000 || limit > 1600 || pipe(p)) { fprintf(stderr, "bad plan or limit\n"); return 2; }
    const pid_t child = fork();
    if (child < 0) return 1;
    if (!child) { close(p[0]); const int r = plan_child(steps, limit, p[1]); fflush(stdout); _exit(r); }
    close(p[1]);
    for (;;) {
        struct pollfd f = { .fd = p[0], .events = POLLIN };
        char c;
        if (stopping || poll(&f, 1, 8000) <= 0 || read(p[0], &c, 1) != 1) break;
    }
    kill(child, SIGTERM); usleep(1500000); kill(child, SIGKILL);
    waitpid(child, &status, 0);
    int bad = 0;
    for (int i = 1; i <= 4; i++) bad |= fan(i, 1000);
    printf("plan_exit=%d restored_full=%d up=%.2f\n", WIFEXITED(status) ? WEXITSTATUS(status) : -1, !bad, now());
    return bad || !WIFEXITED(status) || WEXITSTATUS(status);
}

#define RESET_LINE "/sys/class/leds/reset1/brightness"
#define LOADER "/usr/bin/custom-mcu-loader --load --force-load --reset-delay-ms 200 --probe-window-ms 1000 " \
               "--entry-retry-ms 1000 --reopen-after-reset --stock-write-compat --quiet >/tmp/g1-power-load.log 2>&1"
static bool reset_low(void)
{
    char v[16];
    first_line(RESET_LINE, v, sizeof v);
    return !strcmp(v, "0");
}

/* ---- standby ----
 * MINING is owned by the mining service. This process owns every other state, and the fans, until SIGTERM.
 * A parent watches it: if it dies or stalls, the parent restores the rail and full cooling. */
struct standby { unsigned floor_mv; int cool, limit, fans, deep; };
static bool core_up(void)
{
    uint32_t v = 0;
    take();
    bool ok = regulator_own() && pm_open(&port) == PM_OK && page(1) && word(0x21, 2, &v) == PM_OK;
    printf("core command_found=%u\n", v);
    ok = ok && v >= CORE_MIN && v <= CORE_MV && core_restore(v) && (sleep(1), core_check(CORE_MV, "restored"));
    drop();
    return ok;
}
static const char *state_name = "STOPPING";
static double state_since;
static void publish(const char *name, const struct state *s, int sensor, double age, int fans, unsigned mv, unsigned events, const char *note)
{
    if (strcmp(name, state_name) || !state_since) {
        state_name = name; state_since = now();
        printf("state=%s up=%.2f sensor=%d fans=%d core_mV=%u %s\n", name, now(), sensor, fans, mv, note);
        fflush(stdout);
    }
    FILE *f = fopen("/tmp/g1-power.json.tmp", "w");
    if (!f) return;
    fprintf(f, "{\"state\":\"%s\",\"uptime\":%.1f,\"state_seconds\":%.1f,\"clocks_held\":%s,\"g22_in_reset\":%s,\"progress\":%u,\"g22_ticks\":%u,"
               "\"sensor_code\":%d,\"sensor_age\":%.1f,\"fan_permille\":%d,\"core_target_mv\":%u,\"events\":%u,\"note\":\"%s\"}\n",
            name, now(), now() - state_since, !s->ok ? "null" : s->a == HELD && s->b == HELD ? "true" : "false",
            reset_low() ? "true" : "false", s->progress, s->ticks,
            sensor, age, fans, mv, events, note);
    if (!fclose(f)) rename("/tmp/g1-power.json.tmp", "/tmp/g1-power.json");
}
static bool fans_all(int permille)
{
    int bad = 0;
    for (int i = 1; i <= 4; i++) bad |= fan(i, permille);
    return !bad;
}
static int standby_child(struct standby c, int beat)
{
    struct state s = { 0 };
    unsigned events = 0, mv = CORE_MV;
    int fans = 1000, sensor = 0;
    uint32_t before = 0;
    double seen = now(), rested = 0;
    if (!fans_all(1000)) return 1;
    publish("STOPPING", &s, 0, 0, fans, mv, events, "");
    if (!hold()) return 1;
    s = look();
    publish("COMPUTE_INHIBITED", &s, 0, 0, fans, mv, events, "");
    if (write(beat, "", 1) != 1) return 1;
    if (c.floor_mv < CORE_MV) {
        take();
        const int r = core_down(c.floor_mv, 20, 1, true);
        drop();
        if (r) return 1;
        mv = c.floor_mv;
        s = look();
        publish("RAILS_REDUCED", &s, 0, 0, fans, mv, events, "");
    }
    while (!stopping) {
        uint32_t w = 0, left = 0;
        s = look();
        take();
        const bool have = rd(STATUS_WORD, &w) && rd(STATUS_DELAY, &left);
        drop();
        if (have) sensor = code(w & 0xffff);
        if (have && left > before) seen = now();
        before = left;
        const double age = now() - seen;
        if (!s.ok || age > 40) { puts("fault=lost_g22"); return 1; }
        if (s.a != HELD || s.b != HELD || s.governor || s.watchdog) {
            printf("event=released gates=%x/%x governor=%u watchdog=%u up=%.2f\n", s.a, s.b, s.governor, s.watchdog, now());
            if (++events > 3 || !fans_all(1000) || !hold()) return 1;
            fans = 1000; rested = 0;
        }
        if (sensor > c.limit && fans != 1000) {
            if (!fans_all(1000)) return 1;
            fans = 1000; rested = 0; events++;
        }
        if (fans == 1000 && sensor && sensor <= c.cool) {
            if (!rested) rested = now();
            if (now() - rested >= 30) {
                if (!fans_all(c.fans)) return 1;
                fans = c.fans;
                if (c.deep) break;
            }
        } else rested = 0;
        publish(fans == c.fans && c.fans != 1000 ? "STANDBY" : "COOLING_DOWN", &s, sensor, age, fans, mv, events, "");
        if (write(beat, "", 1) != 1) return 1;
        for (int i = 0; i < 20 && !stopping; i++) usleep(100000);
    }
    if (stopping) return 0;
    /* Deep standby: the G22 stays in reset, so nothing on the board can restart compute. It cannot report
     * temperature either. It is entered only from a cooled, held state that dissipates more than this one. */
    FILE *f = fopen(RESET_LINE, "w");
    if (!f || fputs("0", f) < 0 || fclose(f)) return 1;
    const struct state none = { 0 };
    while (!stopping) {
        char tach[96];
        long stamp = 0; int r[4] = { 0 };
        first_line("/tmp/custom-fan-rpm.txt", tach, sizeof tach);
        sscanf(tach, "%ld %d %d %d %d", &stamp, r, r + 1, r + 2, r + 3);
        if (!reset_low()) { puts("fault=reset_released_by_another_process"); return 1; }
        char note[80];
        snprintf(note, sizeof note, "G22 in reset. tach %d %d %d %d age %ld", r[0], r[1], r[2], r[3], (long)time(0) - stamp);
        publish("STANDBY", &none, sensor, now() - seen, fans, mv, events, note);
        if (write(beat, "", 1) != 1) return 1;
        for (int i = 0; i < 20 && !stopping; i++) usleep(100000);
    }
    return 0;
}
static int standby(struct standby c)
{
    int p[2], status = 1;
    if (c.cool < 1000 || c.limit <= c.cool || c.limit > 1600 || c.fans < 0 || c.fans > 1000 || pipe(p)) return 2;
    const pid_t child = fork();
    if (child < 0) return 1;
    if (!child) { close(p[0]); const int r = standby_child(c, p[1]); fflush(stdout); _exit(r); }
    close(p[1]);
    for (;;) {
        struct pollfd f = { .fd = p[0], .events = POLLIN };
        char b;
        if (stopping || poll(&f, 1, 90000) <= 0 || read(p[0], &b, 1) != 1) break;
    }
    kill(child, SIGTERM);
    for (int i = 0; i < 80 && waitpid(child, &status, WNOHANG) == 0; i++) usleep(100000);
    if (kill(child, SIGKILL) == 0) waitpid(child, &status, WNOHANG);
    /* The child returns 0 only after a stop request, which can reach it before it reaches this process. */
    const bool wanted = stopping || (WIFEXITED(status) && WEXITSTATUS(status) == 0), cool = fans_all(1000);
    bool rail = true;
    if (reset_low()) {
        rail = false;
        for (int i = 0; i < 3 && !rail; i++) { rail = system(LOADER) == 0; printf("g22 reload=%d up=%.2f\n", rail, now()); }
        if (rail) rail = hold();
    }
    if (rail && c.floor_mv < CORE_MV) rail = core_up();
    const struct state s = look();
    publish(wanted && cool && rail ? "STARTING" : "FAULT", &s, 0, 0, 1000, rail ? CORE_MV : 0, 0, wanted ? "" : "standby process ended by itself");
    return wanted && cool && rail ? 0 : 1;
}

int main(int argc, char **argv)
{
    const char *cmd = argc > 1 ? argv[1] : "";
    signal(SIGTERM, on_signal); signal(SIGINT, on_signal); signal(SIGHUP, SIG_IGN); signal(SIGPIPE, SIG_IGN);
    if (!strcmp(cmd, "fan") && argc == 4) {
        const int n = atoi(argv[2]), d = atoi(argv[3]);
        if (n < 0 || n > 4 || d < 0 || d > 1000) return 2;
        int bad = 0;
        for (int i = n ? n : 1; i <= (n ? n : 4); i++) bad |= fan(i, d);
        return bad;
    }
    if (!link_open()) { perror("i2c-0"); return 1; }
    if (!known_app()) return 1;
    if (!strcmp(cmd, "status")) { show("state", look()); sleep(1); show("state", look()); return 0; }
    if (!uart_unowned()) { fprintf(stderr, "mining service still owns the UART\n"); return 1; }
    if (!strcmp(cmd, "hold")) {
        show("before", look());
        const bool ok = hold();
        const struct state a = look(); show("after", a); sleep(2);
        const struct state b = look(); show("later", b);
        const bool idle = a.ok && b.ok && a.progress == b.progress && b.ticks != a.ticks;
        printf("hold=%d progress_stopped=%d g22_alive=%d writes=%lu write_errors=%lu\n", ok, a.progress == b.progress,
               b.ticks != a.ticks, writes, write_errors);
        return ok && idle ? 0 : 1;
    }
    if (!strcmp(cmd, "plan") && argc == 4) return plan(argv[2], atoi(argv[3]));
    if (!strcmp(cmd, "monitor") && argc >= 3) return monitor(atoi(argv[2]), argc > 3 && !strcmp(argv[3], "keep-held"));
    if (!strcmp(cmd, "standby") && argc == 7)
        return standby((struct standby){ (unsigned)atoi(argv[2]), atoi(argv[3]), atoi(argv[4]), atoi(argv[5]), !strcmp(argv[6], "reset") });
    if (!strcmp(cmd, "core-up")) {               /* from any live target back to 1060 mV, verified */
        return core_up() ? 0 : 1;
    }
    if (!strcmp(cmd, "core") && argc >= 5) {
        take();
        const int r = core_down((unsigned)atoi(argv[2]), (unsigned)atoi(argv[3]), (unsigned)atoi(argv[4]), argc > 5 && !strcmp(argv[5], "stay"));
        drop();
        return r;
    }
    if (!strcmp(cmd, "bus-test") && argc == 3) {     /* reads, and PAGE 1 writes, which leave the usual page selected */
        const double end = now() + atoi(argv[2]);
        unsigned long n = 0, bad = 0;
        uint32_t v = 0;
        take();
        if (!regulator_own() || pm_open(&port) != PM_OK) { drop(); return 1; }
        printf("cml before result=%s", pm_name(word(0x7e, 1, &v))); printf(" value=%02x\n", v);
        while (!stopping && now() < end) {
            uint32_t r = 0, t = 0;
            const bool ok = page(1) && word(0x98, 1, &r) == PM_OK && word(0x21, 2, &t) == PM_OK && r == 0x33 && t == CORE_MV;
            n += 5; bad += !ok;
        }
        printf("cml after result=%s", pm_name(word(0x7e, 1, &v))); printf(" value=%02x\n", v);
        printf("bus-test transactions=%lu bad_rounds=%lu retries=%lu line_writes=%lu repeated_writes=%lu\n", n, bad, bus_retries, writes, port.repeats);
        drop();
        return bad != 0;
    }
    if (!strcmp(cmd, "regulator")) {
        take();
        const int r = survey(argc > 2 && !strcmp(argv[2], "pages"));
        printf("regulator exit=%d writes=%lu write_errors=%lu\n", r, writes, write_errors);
        drop();
        return r;
    }
    fprintf(stderr, "usage: g1ctl status | hold | monitor SECONDS [keep-held] | regulator [pages] | fan 0-4 PERMILLE | plan FILE MAX_CODE | core FLOOR STEP SECONDS [stay] | core-up | standby CORE_MV COOL_CODE LIMIT_CODE FAN_PERMILLE reset|hold\n");
    return 2;
}
