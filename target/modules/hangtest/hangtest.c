/* RAM module: foreground-hang test (roadmap B; dummy load only for keyed).
 *
 * Question: if our main-loop code hangs while the radio is keyed, does
 * anything release TX? The stock main loop is cooperative; our tick runs
 * inside it, so a busy loop here stops every stock task, the debug link and
 * the APRS runner exactly as a real hang would. Interrupts stay enabled.
 *
 * The spin is bounded by an iteration count, then the module releases the
 * stock TX request itself, so no power cycle is needed. The host measures the
 * spin as the debug link's silent gap (tools/hang_bench.py).
 *
 * Commands (poke hangtest_cmd; addresses from the build's nm output):
 *   1  spin unkeyed: calibration and watchdog check, no RF
 *   2  keyed hang: needs hangtest_unlock = 0x5A. Refuses unless the APRS
 *      service is disarmed and idle and stock TX is idle. Asserts the stock
 *      TX request every pass (one request alone keys briefly and stock
 *      unwinds it, notes/APRS-TX.md), waits for the runner's keyed predicate,
 *      holds 300 ms, spins, then releases every pass until stock lets go.
 *   3  release the TX request now
 *   9  clear the result
 * hangtest_spin_units: spin length in 2^20-iteration units, 1..64.
 *
 * Never writes stock state: it only calls FUN_FFF44506 (the stock TX request
 * arbiter, as txprobe does) and reads predicates. Entry points: notes/APRS-TX.md.
 * Upload: tools/dbg.py load target/modules/build/hangtest.bin
 */
#include "../../platform/plat.h"

void page(uint8_t *buf, struct overlay *o);
void tick(void);

MODULE_HEADER_HOOKS(1, page, tick);

#define FN_TX_REQUEST 0xFFF44506u   /* 1 = assert request, 0 = release */

#define A_TXREQ    0x11FF0u         /* b1/b2 request sources, b6 band active */
#define A_SEQ      0x11FDDu         /* band sequencer step */
#define A_TXPATH   0x12422u         /* enter-TX sets 0xC0 */
#define A_PREP     0x065Cu          /* bit 7: part of the runner's keyed test */
#define A_KEYED0   0x0675u          /* per-band TX flag, bit 7 */
#define A_KEYED1   0x0695u
#define A_STATUS   0x1C310u         /* struct beacon_status (RUN1) */
#define RUN1_MAGIC 0x52554E31u

#define PASSES_PER_S   1130u
#define KEY_TIMEOUT    PASSES_PER_S             /* enter-TX must start within 1 s */
#define SETTLE         (PASSES_PER_S * 3u / 10u) /* RF up before the hang */
#define FAILSAFE       (PASSES_PER_S * 3u)      /* never hold keyed outside a spin */
#define RELEASE_MAX    (PASSES_PER_S * 2u)      /* release retries before giving up */
#define UNLOCK         0x5Au
#define SPIN_MAX_UNITS 64u

enum { ST_IDLE = 0, ST_KEYING, ST_SETTLE, ST_RELEASE };

enum {                      /* result.outcome */
    OUT_NONE = 0,
    OUT_SPUN = 1,           /* unkeyed spin completed */
    OUT_LOCKED = 2,         /* cmd 2 without the unlock byte */
    OUT_SERVICE = 3,        /* APRS service armed, busy or not present */
    OUT_STOCK_BUSY = 4,     /* stock TX already requested or active */
    OUT_KEY_TIMEOUT = 5,    /* enter-TX never started; released */
    OUT_KEYED_SPUN = 6,     /* keyed hang completed; released */
    OUT_RELEASED = 7,       /* cmd 3 or failsafe release */
    OUT_BAD_UNITS = 8,
    OUT_STUCK = 9           /* stock still keyed 2 s after release: power cycle */
};

struct result {             /* 20 bytes; tools/hang_bench.py parses this layout */
    uint8_t  cmd;
    uint8_t  outcome;
    uint8_t  units;
    uint8_t  txpath_before;  /* 0x12422 just before the spin */
    uint8_t  txpath_after;   /* ... right after it, before our release */
    uint8_t  req_before;     /* 0x11FF0 */
    uint8_t  req_after;
    uint8_t  keyed_after;    /* bit 0: band 0 flag, bit 1: band 1 flag */
    uint32_t pass_before;    /* plat_tick passes; frozen while spinning */
    uint32_t pass_after;
    uint32_t count;          /* completed commands, so the host sees progress */
};

uint8_t hangtest_cmd;
uint8_t hangtest_unlock;
uint8_t hangtest_spin_units = 16;
volatile struct result hangtest_result;

static uint8_t state, pending_outcome;
static uint32_t t_state, t_keyed;

#ifdef MODULE_HOST_TEST
uint8_t host_ram[0x20000];
uint32_t host_passes, host_requests[2], host_spun;
static uint8_t rd8(uint32_t a) { return a < sizeof host_ram ? host_ram[a] : 0u; }
static uint32_t rd32(uint32_t a)
{
    return ((uint32_t)rd8(a) << 24) | ((uint32_t)rd8(a + 1) << 16) |
           ((uint32_t)rd8(a + 2) << 8) | rd8(a + 3);
}
static uint32_t now(void) { return host_passes; }
static void tx_request(uint8_t on) { host_requests[on ? 1 : 0]++; }
static void spin(uint32_t units) { host_spun += units; }
#else
static uint8_t rd8(uint32_t a) __attribute__((noinline));
static uint8_t rd8(uint32_t a) { return *(const volatile uint8_t *)a; }
static uint32_t rd32(uint32_t a) { return *(const volatile uint32_t *)a; }
static uint32_t now(void) { return ((const struct plat_tick *)TICK_ADDR)->passes; }
static void tx_request(uint8_t on) { ((void (*)(uint8_t))FN_TX_REQUEST)(on); }
static void spin(uint32_t units) __attribute__((noinline));
static void spin(uint32_t units)
{
    volatile uint32_t n = units << 20;
    while (n) n--;
}
#endif

static int elapsed(uint32_t t, uint32_t t0, uint32_t d) { return (uint32_t)(t - t0) >= d; }
/* The runner's keyed predicate (target/beacon_run.c). */
static int keyed(void)
{
    return (rd8(A_TXPATH) & 0x80u) && (rd8(A_PREP) & 0x80u) && !rd8(A_SEQ);
}

static int service_idle(void)
{
    /* struct beacon_status: magic +0, armed +8, phase +28 (beacon_status.h). */
    return rd32(A_STATUS) == RUN1_MAGIC && rd32(A_STATUS + 8u) == 0 &&
           rd8(A_STATUS + 28u) == 0;
}

static int stock_tx_idle(void)
{
    return (rd8(A_TXREQ) & 0x46u) == 0 && !(rd8(A_TXPATH) & 0x80u) && !rd8(A_SEQ) &&
           (rd8(A_KEYED0) & 0x80u) == 0 && (rd8(A_KEYED1) & 0x80u) == 0;
}

static void finish(uint8_t outcome)
{
    hangtest_result.outcome = outcome;
    hangtest_result.count++;
    state = ST_IDLE;
}

static void release(uint8_t outcome, uint32_t t)
{
    tx_request(0);
    pending_outcome = outcome;
    state = ST_RELEASE;
    t_state = t;
}

static void do_spin(uint8_t outcome, uint32_t t)
{
    uint8_t units = hangtest_result.units;
    hangtest_result.txpath_before = rd8(A_TXPATH);
    hangtest_result.req_before = rd8(A_TXREQ);
    hangtest_result.pass_before = now();
    spin(units);
    hangtest_result.txpath_after = rd8(A_TXPATH);
    hangtest_result.req_after = rd8(A_TXREQ);
    hangtest_result.keyed_after = (uint8_t)(((rd8(A_KEYED0) >> 7) & 1u) |
                                            ((rd8(A_KEYED1) >> 6) & 2u));
    hangtest_result.pass_after = now();
    if (outcome == OUT_KEYED_SPUN) release(outcome, t);
    else finish(outcome);
}

static void command(uint8_t c, uint32_t t)
{
    uint8_t units = hangtest_spin_units;
    uint8_t unlocked = hangtest_unlock == UNLOCK;
    hangtest_unlock = 0;                         /* one use per unlock */
    if (state != ST_IDLE && c != 3) return;      /* busy: ignore */
    hangtest_result.cmd = c;
    hangtest_result.units = units;
    switch (c) {
    case 1:
        if (units == 0 || units > SPIN_MAX_UNITS) { finish(OUT_BAD_UNITS); break; }
        do_spin(OUT_SPUN, t);
        break;
    case 2:
        if (units == 0 || units > SPIN_MAX_UNITS) { finish(OUT_BAD_UNITS); break; }
        if (!unlocked) { finish(OUT_LOCKED); break; }
        if (!service_idle()) { finish(OUT_SERVICE); break; }
        if (!stock_tx_idle()) { finish(OUT_STOCK_BUSY); break; }
        tx_request(1);
        state = ST_KEYING;
        t_state = t_keyed = t;
        break;
    case 3:
        release(OUT_RELEASED, t);
        break;
    case 9:
        hangtest_result.outcome = OUT_NONE;
        hangtest_result.count = 0;
        break;
    default:
        break;
    }
}

void tick(void)
{
    uint32_t t = now();
    if (hangtest_cmd) {
        uint8_t c = hangtest_cmd;
        hangtest_cmd = 0;
        command(c, t);
        return;
    }
    switch (state) {
    case ST_KEYING:
    case ST_SETTLE:
        if (elapsed(t, t_keyed, FAILSAFE)) { release(OUT_RELEASED, t); break; }
        tx_request(1);                           /* per pass, as the runner does */
        if (state == ST_KEYING) {
            if (keyed()) { state = ST_SETTLE; t_state = t; }
            else if (elapsed(t, t_state, KEY_TIMEOUT)) release(OUT_KEY_TIMEOUT, t);
        } else if (elapsed(t, t_state, SETTLE)) {
            do_spin(OUT_KEYED_SPUN, t);
        }
        break;
    case ST_RELEASE:
        if (!(rd8(A_TXPATH) & 0x80u) && !rd8(A_SEQ)) finish(pending_outcome);
        else if (elapsed(t, t_state, RELEASE_MAX)) finish(OUT_STUCK);
        else tx_request(0);                      /* until stock lets go */
        break;
    default:
        break;
    }
}

static void put(uint8_t *row, unsigned *x, char c) { if (*x < PAGE_COLS) row[(*x)++] = (uint8_t)c; }
static void put_s(uint8_t *row, unsigned *x, const char *s) { while (*s) put(row, x, *s++); }
static void put_hex(uint8_t *row, unsigned *x, uint32_t v, unsigned digits)
{
    static const char hex[] = "0123456789ABCDEF";
    while (digits--) put(row, x, hex[(v >> (digits * 4u)) & 0xFu]);
}

void page(uint8_t *buf, struct overlay *o)
{
    static const char sig[] = "CPU M";
    const uint8_t *l1 = buf + PAGE_HDR + PAGE_COLS + 7;
    uint8_t *row = buf + PAGE_HDR + 5u * PAGE_COLS;
    unsigned i, x = 0;
    (void)o;
    for (i = 0; i < 5; i++)
        if (l1[i] != (uint8_t)sig[i]) return;
    for (i = 0; i < 2u * PAGE_COLS; i++) row[i] = ' ';
    put_s(row, &x, "HANG ST"); put_hex(row, &x, state, 1);
    put_s(row, &x, " OUT"); put_hex(row, &x, hangtest_result.outcome, 1);
    put_s(row, &x, " U"); put_hex(row, &x, hangtest_spin_units, 2);
    put_s(row, &x, " N"); put_hex(row, &x, hangtest_result.count & 0xFFu, 2);
    row += PAGE_COLS; x = 0;
    put_s(row, &x, "T"); put_hex(row, &x, hangtest_result.txpath_before, 2);
    put(row, &x, '>'); put_hex(row, &x, hangtest_result.txpath_after, 2);
    put_s(row, &x, " R"); put_hex(row, &x, hangtest_result.req_before, 2);
    put(row, &x, '>'); put_hex(row, &x, hangtest_result.req_after, 2);
    put_s(row, &x, " K"); put_hex(row, &x, hangtest_result.keyed_after, 1);
    put_s(row, &x, " NOW T"); put_hex(row, &x, rd8(A_TXPATH), 2);
}

#ifdef MODULE_HOST_TEST
/* test_modules.c drives page()/tick(); this keeps the state machine moving. */
void test_hooks(unsigned frame)
{
    host_passes++;
    if (frame % 5000u == 10u) hangtest_cmd = 1;
    if (frame % 5000u == 2000u) { hangtest_unlock = UNLOCK; hangtest_cmd = 2; }
}
#endif
