/* RAM module: APRS status page on the version screen.
 * Reads the autonomous runner (struct run_state at 0x1C310, target/beacon_run.c)
 * and the GPS fix block (notes/GPS-LIVE.md); draws armed state, countdown, fix,
 * Maidenhead grid, position and counters. Read-only: it never writes radio
 * state, only the page buffer. Upload: tools/dbg.py load build/status.bin */
#include "../../platform/plat.h"
#include "../../aprs_packet.h"
#include "../../service/runner.h"
#include <stddef.h>
#ifdef INTEGRATED_BUILD
#include "../../aprs_gps.h"
#endif

void page(uint8_t *buf, struct overlay *o);
MODULE_HEADER(3, page);

#define W 26
#define RUN_POOL     0x0001C310u
#define FIX_STATE    0x00013909u      /* == 3: committed fix */
#define FIX_MODE     0x00013B7Eu      /* accepted modes are policy, not proved fix dimensions */
#define FIX_LAT      0x00013B8Au      /* deg, min*1000 BE16, 'N'/'S' */
#define FIX_LON      0x00013B8Eu      /* deg, min*1000 BE16, 'E'/'W' */
#define PASSES_PER_S 1216u            /* runner's nominal rate; display only */

#ifdef MODULE_HOST_TEST
extern uint8_t status_test_ram[0x20000];
static uint8_t rd8(uint32_t a) { return status_test_ram[a & 0x1FFFF]; }
#else
static uint8_t rd8(uint32_t a) { return *(volatile uint8_t *)a; }
#endif
static uint32_t rd32(uint32_t a)    /* big-endian, matches RX data order */
{
    return (uint32_t)rd8(a) << 24 | (uint32_t)rd8(a + 1) << 16 | (uint32_t)rd8(a + 2) << 8 | rd8(a + 3);
}
static uint16_t rd16(uint32_t a) { return (uint16_t)(rd8(a) << 8 | rd8(a + 1)); }

/* struct run_state offsets (beacon_run.c) */
enum { R_MAGIC = offsetof(struct beacon_status, magic),
       R_PASSES = offsetof(struct beacon_status, passes),
       R_ARMED = offsetof(struct beacon_status, armed),
       R_NEXT = offsetof(struct beacon_status, next_slot),
       R_FRAMES = offsetof(struct beacon_status, frames),
       R_SKIPPED = offsetof(struct beacon_status, skipped),
       R_PHASE = offsetof(struct beacon_status, phase),
       R_FAULT = offsetof(struct beacon_status, fault),
       R_REV = offsetof(struct beacon_status, rev),
       R_NOW_MS = offsetof(struct beacon_status_timed, now_ms) };

static uint8_t *row(uint8_t *buf, unsigned r) { return buf + PAGE_HDR + r * PAGE_COLS; }

static void clear_row(uint8_t *buf, unsigned r)
{
    uint8_t *p = row(buf, r);
    unsigned i;
    for (i = 0; i < W; i++) p[i] = ' ';
}

static unsigned put(uint8_t *buf, unsigned r, unsigned col, const char *s)
{
    uint8_t *p = row(buf, r);
    for (; *s && col < W; s++, col++) p[col] = (uint8_t)*s;
    return col;
}

static unsigned put_uint(uint8_t *buf, unsigned r, unsigned col, uint32_t v, unsigned min_digits)
{
    char d[11];
    unsigned n = 0;
    do { d[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 10);
    while (n < min_digits && n < 10) d[n++] = '0';
    while (n && col < W) row(buf, r)[col++] = (uint8_t)d[--n];
    return col;
}

/* Signed position in thousandths of a minute; 0 hemisphere byte -> invalid. */
static int coord(uint32_t a, int32_t *out, unsigned max_deg, char pos, char neg)
{
    uint8_t deg = rd8(a), hemi = rd8(a + 3);
    uint16_t mth = rd16(a + 1);
    int32_t v;
    if (deg > max_deg || mth >= 60000u || (hemi != pos && hemi != neg)) return 0;
    v = (int32_t)deg * 60000 + mth;
    *out = hemi == neg ? -v : v;
    return 1;
}

static void put_coord(uint8_t *buf, unsigned r, const char *label, uint32_t a, unsigned max_deg)
{
    unsigned c = put(buf, r, 0, label);
    uint8_t deg = rd8(a), hemi = rd8(a + 3);
    uint16_t mth = rd16(a + 1);
    c = put_uint(buf, r, c, deg, max_deg > 90 ? 3 : 2);
    c = put(buf, r, c, " ");
    c = put_uint(buf, r, c, mth / 1000u, 2);
    c = put(buf, r, c, ".");
    c = put_uint(buf, r, c, mth % 1000u, 3);
    c = put(buf, r, c, " ");
    if (c < W) row(buf, r)[c] = hemi;
}

/* 6-character Maidenhead locator from thousandths of a minute. */
static void grid(char out[7], int32_t lat, int32_t lon)
{
    /* shift to positive: lon + 180 deg, lat + 90 deg, units of 1/1000 minute */
    uint32_t x = (uint32_t)(lon + 180 * 60000), y = (uint32_t)(lat + 90 * 60000);
    const uint32_t deg = 60000u;
    out[0] = (char)('A' + x / (20 * deg));
    out[1] = (char)('A' + y / (10 * deg));
    out[2] = (char)('0' + (x % (20 * deg)) / (2 * deg));
    out[3] = (char)('0' + (y % (10 * deg)) / deg);
    out[4] = (char)('a' + (x % (2 * deg)) / (5 * 1000u));   /* 5 minutes of lon */
    out[5] = (char)('a' + (y % deg) / (25 * 100u));          /* 2.5 minutes of lat */
    out[6] = 0;
}

static int is_version_page(const uint8_t *buf)
{
    const uint8_t *l1 = buf + PAGE_HDR + PAGE_COLS + 7;     /* "CPU M" */
    return l1[0] == 'C' && l1[1] == 'P' && l1[2] == 'U' && l1[3] == ' ' && l1[4] == 'M';
}

void page(uint8_t *buf, struct overlay *o)
{
    static const char *const phases[6] = { "IDLE", "KEYING", "ROUTE", "SENDING", "RELEASE", "FAULT" };
    static const char *const faults[9] = { "", "KEY", "ROUTE", "TX LOST", "STALL", "DEADLINE", "ARM", "CLOCK", "RX" };
    uint32_t magic = rd32(RUN_POOL + R_MAGIC);
    uint16_t rev = rd16(RUN_POOL + R_REV);
    int runner_ok = magic == BEACON_STATUS_MAGIC &&
        (rev == BEACON_STATUS_REV || rev == BEACON_STATUS_TIMED_REV);
    int32_t lat = 0, lon = 0;
    int have_fix, pos_ok;
    struct aprs_input input = {0};
#ifndef INTEGRATED_BUILD
    unsigned manual, i;
#endif
    unsigned r, c;
    uint8_t phase, fault;
    (void)o;

    if (!is_version_page(buf)) return;
    for (r = 0; r < 7; r++)
        if (r != 1) clear_row(buf, r);                       /* row 1 stays: signature */

    /* row 0: runner state */
    phase = rd8(RUN_POOL + R_PHASE);
    fault = rd8(RUN_POOL + R_FAULT);
    if (!runner_ok) {
        put(buf, 0, 0, "APRS RUNNER NOT LOADED");
    } else if (phase == 5) {
        c = put(buf, 0, 0, "APRS FAULT ");
        put(buf, 0, c, fault < 9 ? faults[fault] : "?");
    } else if (phase >= BEACON_PHASE_REQUEST && phase <= BEACON_PHASE_RELEASE) {
        c = put(buf, 0, 0, "APRS TX ");
        put(buf, 0, c, phases[phase]);
    } else if (rd32(RUN_POOL + R_ARMED) == 0) {
        put(buf, 0, 0, "APRS DISARMED");
    } else {
        uint32_t now = rd32(RUN_POOL + (rev == BEACON_STATUS_TIMED_REV ? R_NOW_MS : R_PASSES));
        uint32_t next = rd32(RUN_POOL + R_NEXT);
        uint32_t units = rev == BEACON_STATUS_TIMED_REV ? 1000u : PASSES_PER_S;
        uint32_t s = (int32_t)(next - now) > 0 ? (next - now) / units : 0;
        c = put(buf, 0, 0, "APRS ARMED  next ~");
        c = put_uint(buf, 0, c, s / 60u, 1);
        c = put(buf, 0, c, ":");
        put_uint(buf, 0, c, s % 60u, 2);
    }

    /* rows 2-4: fix, grid, position */
    pos_ok = coord(FIX_LAT, &lat, 90, 'N', 'S') && coord(FIX_LON, &lon, 180, 'E', 'W');
#ifdef INTEGRATED_BUILD
    have_fix = aprs_gps_snapshot(&input, rd8);
    if (have_fix) {
        lat = (int32_t)input.record[0] * 60000 + ((unsigned)input.record[1] << 8) + input.record[2];
        lon = (int32_t)input.record[4] * 60000 + ((unsigned)input.record[5] << 8) + input.record[6];
        if (input.record[3] == 'S') lat = -lat;
        if (input.record[7] == 'W') lon = -lon;
    }
    pos_ok = 0; /* combined renderer uses the coordinate rows for RX/TX stats */
#else
    input.state = rd8(FIX_STATE); input.mode = rd8(FIX_MODE);
    input.age_slot = rd8(0x13B7Fu); input.age_hi = rd8(0x13B80u); input.age_lo = rd8(0x13B81u);
    for (i = 0; i < 12; ++i) input.record[i] = rd8(FIX_LAT + i);
    have_fix = pos_ok && aprs_position_verdict(&input, 0, &manual) == APRS_ALLOWED;
#endif
    if (have_fix) {
        char g[7];
        grid(g, lat, lon);
#ifdef INTEGRATED_BUILD
        c = put(buf, 2, 0, "GPS LIVE FIX");
#else
        c = put(buf, 2, 0, "GPS POLICY OK");
#endif
        c = put(buf, 2, 14, "GRID ");
        put(buf, 2, c, g);
    } else {
#ifdef INTEGRATED_BUILD
        c = put(buf, 2, 0, "GPS WAIT (source ");
#else
        c = put(buf, 2, 0, "NO FIX (state ");
#endif
        c = put_uint(buf, 2, c, rd8(FIX_STATE), 1);
        put(buf, 2, c, ")");
    }
    if (pos_ok) {
        put_coord(buf, 3, "LAT  ", FIX_LAT, 90);
        put_coord(buf, 4, "LON ", FIX_LON, 180);
    }

    /* rows 5-6: counters and phase */
    if (runner_ok) {
        c = put(buf, 5, 0, "TX ");
        c = put_uint(buf, 5, c, rd16(RUN_POOL + R_FRAMES), 1);
        c = put(buf, 5, c, "   SKIP ");
        put_uint(buf, 5, c, rd16(RUN_POOL + R_SKIPPED), 1);
        c = put(buf, 6, 0, "PHASE ");
        put(buf, 6, c, phase < 6 ? phases[phase] : "?");
    }
}

#ifdef MODULE_HOST_TEST
/* Host test: vary the fake RAM every frame, including hostile values. */
#include <stdlib.h>
uint8_t status_test_ram[0x20000];
void test_hooks(unsigned frame);
void test_hooks(unsigned frame)
{
    unsigned i;
    if (frame % 7 == 0) {
        for (i = 0; i < 36; i++) status_test_ram[RUN_POOL + i] = (uint8_t)rand();
        for (i = 0; i < 12; i++) status_test_ram[0x13B7E + i] = (uint8_t)rand();
        status_test_ram[FIX_STATE] = (uint8_t)(rand() % 5);
    } else if (frame % 7 == 1) {                         /* a realistic armed fix */
        static const uint8_t lat[4] = { 47, 0x41, 0xDC, 'N' }, lon[4] = { 122, 0x4F, 0x9D, 'W' };
        for (i = 0; i < 4; i++) { status_test_ram[FIX_LAT + i] = lat[i]; status_test_ram[FIX_LON + i] = lon[i]; }
        status_test_ram[FIX_STATE] = 3; status_test_ram[FIX_MODE] = 3;
        status_test_ram[RUN_POOL] = 'R'; status_test_ram[RUN_POOL+1] = 'U';
        status_test_ram[RUN_POOL+2] = 'N'; status_test_ram[RUN_POOL+3] = '1';
        status_test_ram[RUN_POOL+R_REV] = 0;
        status_test_ram[RUN_POOL+R_REV+1] = BEACON_STATUS_REV;
        status_test_ram[RUN_POOL + 11] = 1;              /* armed */
        status_test_ram[RUN_POOL + R_PHASE] = 0;
    }
}
#endif
