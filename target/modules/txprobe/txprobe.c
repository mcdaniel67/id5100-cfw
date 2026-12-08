/* RAM module: TX-path probe (dummy load only).
 *
 * Drives the stock keying path from the background tick — the same task
 * context stock uses — and records what the predicates do, so GLUE-ABI's
 * request contract can be checked on hardware instead of trusted.
 *
 * Nothing here is permanent: a power-cycle unloads it, and an internal
 * auto-release fires if a burst is left keyed too long.
 *
 * Control byte (poke it, address printed by the build as _txprobe_cmd):
 *   0 = idle   1 = assert TX only (carrier)   2 = start stock tone
 *   3 = release TX   4 = stop timer/DMA/DAC   5 = carrier test (assert,
 *   hold, release)   6 = tone burst (assert, hold, tone, hold, release)
 *   9 = clear the log
 *
 * Entry points and predicates: notes/APRS-TX.md/§3.
 * Upload: tools/dbg.py load target/modules/build/txprobe.bin
 */
#include "../../platform/plat.h"

void page(uint8_t *buf, struct overlay *o);
void tick(void);

MODULE_HEADER_HOOKS(1, page, tick);

/* Stock code we may call (R1 low byte carries a narrow argument). */
#define FN_TX_REQUEST 0xFFF44506u   /* 1 = assert request, 0 = release */
#define FN_TONE_START 0xFFF031C5u   /* stock tone, index from 0x13901 */
#define FN_ROUTE_ON   0xFFF1B65Au  /* stock manual DTMF routing entry */
#define FN_ROUTE_OFF  0xFFF1B545u  /* stock tone/DTMF teardown */
#define FN_STOP       0xFFF24628u   /* timer/DMA/DAC off */

/* Predicates. */
#define A_TXREQ    0x11FF0u         /* b1/b2 accepted request, b6 band busy */
#define A_SEQ      0x11FDDu         /* sequencer busy */
#define A_EVAL     0x11FEEu         /* one-shot evaluate latch */
#define A_BANDCFG  0x11FECu         /* bit 7 gates band selection */
#define A_TXPATH   0x12422u         /* bit 7 = in the TX path */
#define A_TONEIDX  0x13901u
#define A_KEYED0   0x0675u          /* keyed flag, band 0 (bit 7) */
#define A_KEYED1   0x0695u          /* keyed flag, band 1 */
#define A_DTMUTE   0x8C030u         /* bit 3: read only, never write */
#define A_PREP     0x065Cu          /* enter-TX sets bit 6 */
#define A_PREP2    0x065Bu          /* enter-TX sets bit 4 */
#define A_STEP     0x11FDDu

#define MS(ms)     ((unsigned)((ms) * 1130u / 1000u))   /* passes at ~1130/s */
#define HOLD_CARRIER   MS(500)
#define HOLD_PRE_TONE  MS(250)
#define HOLD_TONE      MS(900)
#define HOLD_REFRESH   MS(2000)
#define AUTO_RELEASE   MS(5000)

enum { ST_IDLE = 0, ST_CARRIER, ST_TONE_WAIT, ST_TONE, ST_HOLD, ST_HOLD_TONE,
       ST_HOLD_LATCH, ST_HOLD_EVERY, ST_HOLD_EVERY_TONE };

#define LOG_N 24u

struct rec {                 /* 16 bytes; the PC parses this layout */
    uint32_t pass;
    uint8_t  ev;        /* 0x80|c = before a command, c = after, 0x40 = sample */
    uint8_t  req;       /* 0x11FF0 */
    uint8_t  seq;       /* 0x11FDD */
    uint8_t  txp;       /* 0x12422 */
    uint8_t  cfg;       /* 0x11FEC */
    uint8_t  k0;        /* keyed band 0 */
    uint8_t  k1;        /* keyed band 1 */
    uint8_t  dtm;       /* DTMUTE bit */
    uint8_t  prep;      /* 0x65C (enter-TX sets 0x40) */
    uint8_t  prep2;     /* 0x65B (enter-TX sets 0x10) */
    uint8_t  pad[2];
};

/* Pokeable control byte; the build prints its address. */
uint8_t txprobe_cmd;
/* Command 10 writes stock state (the 0x11FEE evaluate latch), so it needs a
 * second, deliberate unlock: 0x5A. Everything else only calls stock functions. */
uint8_t txprobe_allow_state;
/* Hold length in seconds for the hold modes (11/10/7/8); poke it to taste. */
uint8_t txprobe_hold_s = 2;

static uint8_t  state, last_ev;
static uint32_t t_state, t_keyed, t_hold, prev_sig;
/* volatile: nothing in the module reads it back, and the PC peeks it, so
 * the stores must survive optimisation. */
static volatile struct rec log_buf[LOG_N];
static uint8_t  log_head;                 /* monotonically increasing, mod LOG_N */
static uint32_t log_total;

#ifdef MODULE_HOST_TEST
/* Host test: no hardware. Reads come from a flat fake, calls do nothing, and
 * the pass counter is ours so the state machine still advances. */
static uint8_t  host_ram[0x14000];
static uint32_t host_passes;

static uint8_t rd8(uint32_t addr)
{
    return (addr < sizeof host_ram) ? host_ram[addr] : 0u;
}

static uint32_t now(void) { return host_passes++; }
void host_poke(uint32_t addr, uint8_t val);
#else
/* noinline: with a constant address GCC folds the read and then complains that
 * the object at, say, 0x0675 has no declared bounds. Keeping it a call keeps the
 * address opaque, the same way gps.c's variable-argument read does. */
static uint8_t rd8(uint32_t addr) __attribute__((noinline));
static uint8_t rd8(uint32_t addr) { return *(const volatile uint8_t *)addr; }
static uint32_t now(void) { return ((const struct plat_tick *)TICK_ADDR)->passes; }
#endif

#ifdef MODULE_HOST_TEST
void host_poke(uint32_t addr, uint8_t val) { if (addr < 0x14000u) host_ram[addr] = val; }
static void wr8(uint32_t addr, uint8_t val) { host_poke(addr, val); }
#else
static void wr8(uint32_t addr, uint8_t val) __attribute__((noinline));
static void wr8(uint32_t addr, uint8_t val) { *(volatile uint8_t *)addr = val; }
#endif

static void call_narrow(uint32_t fn, uint8_t arg)
{
#ifdef MODULE_HOST_TEST
    (void)fn; (void)arg;
#else
    ((void (*)(uint8_t))fn)(arg);
#endif
}

static void call_void(uint32_t fn)
{
#ifdef MODULE_HOST_TEST
    (void)fn;
#else
    ((void (*)(void))fn)();
#endif
}

static void log_one(uint8_t ev)
{
    volatile struct rec *r = &log_buf[log_head % LOG_N];
    r->pass = now();
    r->ev = ev;
    r->req = rd8(A_TXREQ);
    r->seq = rd8(A_SEQ);
    r->txp = rd8(A_TXPATH);
    r->cfg = rd8(A_BANDCFG);
    r->k0 = rd8(A_KEYED0);
    r->k1 = rd8(A_KEYED1);
    r->dtm = rd8(A_DTMUTE) & 0x08u;
    r->prep = rd8(A_PREP);
    r->prep2 = rd8(A_PREP2);
    r->pad[0] = 0; r->pad[1] = 0;
    log_head++;
    log_total++;
}

static void enter(uint8_t st, uint32_t t)
{
    state = st;
    t_state = t;
}

static uint32_t sig(void)
{
    return ((uint32_t)rd8(A_TXREQ) << 24) | ((uint32_t)rd8(A_SEQ) << 16) |
           ((uint32_t)rd8(A_TXPATH) << 8) | (uint32_t)rd8(A_KEYED1);
}

/* Log on every change of the keying signature (so edges are exact) plus a
 * heartbeat while something is held. */
static void sample(uint32_t t)
{
    uint32_t s = sig();
    if (s != prev_sig) {
        prev_sig = s;
        log_one(state == ST_IDLE ? 0x41u : 0x40u);
    } else if (state != ST_IDLE && (t & 0x3Fu) == 0) {
        log_one(0x40u);
    }
}

static uint32_t hold_passes(void)
{
    uint32_t s = txprobe_hold_s ? txprobe_hold_s : 1u;
    return s * 1130u;
}

static int elapsed(uint32_t t, uint32_t t0, unsigned hold)
{
    return (uint32_t)(t - t0) >= hold;
}

void tick(void)
{
    uint32_t t = now();

    /* Failsafe: never leave a burst keyed. */
    if ((state == ST_CARRIER || state == ST_TONE_WAIT || state == ST_TONE) &&
        elapsed(t, t_keyed, t_hold + AUTO_RELEASE)) {
        log_one(0xE0u);
        call_narrow(FN_TX_REQUEST, 0);
        enter(ST_IDLE, t);
        last_ev = 0xE0u;
        return;
    }

    if (txprobe_cmd != 0) {
        uint8_t c = txprobe_cmd;
        txprobe_cmd = 0;
        log_one((uint8_t)(0x80u | c));          /* snapshot before the call */
        switch (c) {
        case 1:                                  /* assert TX, hold */
            call_narrow(FN_TX_REQUEST, 1);
            t_keyed = t;
            enter(ST_CARRIER, t);
            break;
        case 2:                                  /* stock tone */
            call_void(FN_TONE_START);
            enter(ST_TONE, t);
            break;
        case 3:                                  /* release */
            call_narrow(FN_TX_REQUEST, 0);
            enter(ST_IDLE, t);
            break;
        case 4:                                  /* timer/DMA/DAC off */
            call_void(FN_STOP);
            enter(ST_IDLE, t);
            break;
        case 5:                                  /* carrier: assert, hold, release */
        case 6:                                  /* tone burst: assert, wait, tone, hold, release */
            call_narrow(FN_TX_REQUEST, 1);
            t_keyed = t;
            enter(c == 6 ? ST_TONE_WAIT : ST_CARRIER, t);
            break;
        case 7:                                  /* hold: re-assert while unkeyed */
            call_narrow(FN_TX_REQUEST, 1);
            t_keyed = t;
            t_hold = hold_passes();
            enter(ST_HOLD, t);
            break;
        case 8:                                  /* hold + stock tone, from the start */
            call_narrow(FN_TX_REQUEST, 1);
            call_void(FN_TONE_START);
            t_keyed = t;
            t_hold = hold_passes();
            enter(ST_HOLD_TONE, t);
            break;
        case 11:                                 /* hold: assert on every pass */
            call_narrow(FN_TX_REQUEST, 1);
            t_keyed = t;
            t_hold = hold_passes();
            enter(ST_HOLD_EVERY, t);
            break;
        case 12:                                 /* steady hold + stock tone */
            call_narrow(FN_TX_REQUEST, 1);
            call_void(FN_TONE_START);
            t_keyed = t;
            t_hold = hold_passes();
            enter(ST_HOLD_EVERY_TONE, t);
            break;
        case 10:                                 /* hold + evaluate latch each pass */
            t_hold = hold_passes();
            if (txprobe_allow_state == 0x5Au) {
                call_narrow(FN_TX_REQUEST, 1);
                wr8(A_EVAL, 1);
                t_keyed = t;
                enter(ST_HOLD_LATCH, t);
            }
            break;
        case 13:                                 /* stock DTMF routing, while held */
            call_void(FN_ROUTE_ON);
            break;
        case 14:                                 /* stock DTMF cleanup */
            call_void(FN_ROUTE_OFF);
            break;
        case 9:
            log_head = 0;
            log_total = 0;
            enter(ST_IDLE, t);
            break;
        default:
            break;
        }
        log_one(c);                              /* snapshot after the call */
        last_ev = c;
        sample(t);
        return;
    }

    /* Sequenced holds: assert -> (wait) -> tone -> release. */
    if (state == ST_CARRIER && elapsed(t, t_state, HOLD_CARRIER)) {
        call_narrow(FN_TX_REQUEST, 0);
        log_one(0x31u);
        enter(ST_IDLE, t);
    } else if (state == ST_TONE_WAIT && elapsed(t, t_state, HOLD_PRE_TONE)) {
        call_void(FN_TONE_START);
        log_one(0x32u);
        enter(ST_TONE, t);
    } else if (state == ST_TONE && elapsed(t, t_state, HOLD_TONE)) {
        call_narrow(FN_TX_REQUEST, 0);
        log_one(0x33u);
        enter(ST_IDLE, t);
    } else if (state == ST_HOLD_EVERY || state == ST_HOLD_EVERY_TONE) {
        if (elapsed(t, t_state, t_hold)) {
            call_narrow(FN_TX_REQUEST, 0);
            log_one(0x3Bu);
            enter(ST_IDLE, t);
        } else {
            call_narrow(FN_TX_REQUEST, 1);       /* request on every pass */
        }
    } else if (state == ST_HOLD_LATCH) {
        if (elapsed(t, t_state, t_hold)) {
            call_narrow(FN_TX_REQUEST, 0);
            log_one(0x39u);
            enter(ST_IDLE, t);
        } else {
            wr8(A_EVAL, 1);                      /* re-arm the one-shot evaluate */
            if ((rd8(A_TXPATH) & 0x80u) == 0) call_narrow(FN_TX_REQUEST, 1);
        }
    } else if (state == ST_HOLD || state == ST_HOLD_TONE) {
        if (elapsed(t, t_state, t_hold)) {
            call_narrow(FN_TX_REQUEST, 0);
            log_one(state == ST_HOLD ? 0x35u : 0x37u);
            enter(ST_IDLE, t);
        } else if ((rd8(A_TXPATH) & 0x80u) == 0) {
            call_narrow(FN_TX_REQUEST, 1);       /* stock dropped it: re-assert */
            log_one(0x36u);
        }
    }
    sample(t);
}

static void put(uint8_t *row, unsigned *x, char c)
{
    if (*x < PAGE_COLS) row[(*x)++] = (uint8_t)c;
}

static void put_hex(uint8_t *row, unsigned *x, uint32_t v, unsigned digits)
{
    static const char hex[] = "0123456789ABCDEF";
    while (digits--) put(row, x, hex[(v >> (digits * 4u)) & 0xFu]);
}

static void blank(uint8_t *row)
{
    unsigned i;
    for (i = 0; i < PAGE_COLS; i++) row[i] = ' ';
}

void page(uint8_t *buf, struct overlay *o)
{
    static const char sig[] = "CPU M";
    const uint8_t *l1 = (const uint8_t *)buf + PAGE_HDR + PAGE_COLS + 7;
    uint8_t *row;
    unsigned i, x;

    (void)o;
    for (i = 0; i < 5; i++)
        if (l1[i] != (uint8_t)sig[i]) return;

    /* row 4: state, command, last event, log count */
    row = buf + PAGE_HDR + 4u * PAGE_COLS;
    blank(row);
    x = 0;
    put(row, &x, 'S'); put(row, &x, 'T'); put_hex(row, &x, state, 1);
    put(row, &x, ' '); put(row, &x, 'C'); put(row, &x, 'M'); put(row, &x, 'D');
    put_hex(row, &x, txprobe_cmd, 2);
    put(row, &x, ' '); put(row, &x, 'E'); put(row, &x, 'V');
    put_hex(row, &x, last_ev, 2);
    put(row, &x, ' '); put(row, &x, 'N');
    put_hex(row, &x, log_total & 0xFFu, 3);

    /* row 5: the request/arbiter predicates */
    row = buf + PAGE_HDR + 5u * PAGE_COLS;
    blank(row);
    x = 0;
    put(row, &x, 'R'); put_hex(row, &x, rd8(A_TXREQ), 2);
    put(row, &x, ' '); put(row, &x, 'S'); put_hex(row, &x, rd8(A_SEQ), 2);
    put(row, &x, ' '); put(row, &x, 'T'); put_hex(row, &x, rd8(A_TXPATH), 2);
    put(row, &x, ' '); put(row, &x, 'C'); put_hex(row, &x, rd8(A_BANDCFG), 2);
    put(row, &x, ' '); put(row, &x, 'E'); put_hex(row, &x, rd8(A_EVAL), 2);

    /* row 6: keyed flags, mute bit, tone index */
    row = buf + PAGE_HDR + 6u * PAGE_COLS;
    blank(row);
    x = 0;
    put(row, &x, 'K'); put(row, &x, '0'); put_hex(row, &x, rd8(A_KEYED0), 2);
    put(row, &x, ' '); put(row, &x, 'K'); put(row, &x, '1');
    put_hex(row, &x, rd8(A_KEYED1), 2);
    put(row, &x, ' '); put(row, &x, 'D'); put_hex(row, &x, rd8(A_DTMUTE) & 0x08u, 1);
    put(row, &x, ' '); put(row, &x, 'I'); put_hex(row, &x, rd8(A_TONEIDX), 2);
}

#ifdef MODULE_HOST_TEST
/* Cycle commands so the state machine and the log run under ASan. */
void test_hooks(unsigned frame)
{
    static const uint8_t script[] = { 5, 6, 1, 2, 3, 4, 9 };
    unsigned v = (frame / 500u) % (sizeof script + 1u);

    if (frame && v == ((frame - 1u) / 500u) % (sizeof script + 1u)) return;
    txprobe_cmd = v ? script[v - 1u] : 0;
}
#endif
