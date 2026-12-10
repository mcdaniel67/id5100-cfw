/* Autonomous slot runner (BEACON_AUTO builds).
 *
 * Armed by holding the MENU key, disarmed by holding QUICK, both edge-gated on
 * the head's key-event pair (`0x12046 == 0x1D`, id below). While armed it runs
 * one APRS position packet every RUN_INTERVAL passes of the main-loop hook:
 * snapshot the live fix, build the frame on the radio, publish it into the
 * staged slot, then key, enter the stock audio route, run the cave ISR, leave
 * the route and release.
 *
 * Safety properties this file must keep:
 *   - disarmed unless a human held the arm key since power-up (state is RAM);
 *   - a measured fix is mandatory: policy is NO_FIX_OFF, so a manual or stale
 *     position produces no packet at all (no NOFIX frames from this build);
 *   - one burst at a time, one frame per slot, interval counted in passes;
 *   - a fault stops the runner; the integrated build clears it on an explicit
 *     ARM/DISARM once TX is idle, and retries only a key timeout (pre-RF);
 *   - the release path is the proven one (route cleanup, then request 0).
 *
 * `RUN_INTERVAL` is in main-loop passes: measured 1216.1 passes/s on 1.31
 * (`dbg.py peek 0x1C300 4` twice, 30 s apart), so 3 min = 218 905.  The rate is
 * a measured property, not a contract; re-measure before trusting the cadence.
 *
 * BEACON_TIMED is the opt-in integrated-service variant: aprs_run_step_at()
 * takes qualified milliseconds and receiver ownership permission. Its RUN1
 * rev 3 record retains diagnostic passes but uses ms for timers/holds.
 * target/service and notes/APRS-SERVICE.md hold the contract and checks. */
#include "aprs_fixed.h"
#include "aprs_packet.h"
#include "beacon/packet_slot.h"
#include "beacon_status.h"
#ifdef BEACON_TIMED
#include "service/runner.h"
#endif
#ifdef INTEGRATED_BUILD
#include "aprs_gps.h"
#include "settings/runtime.h"
#endif

/* 0x1C304..0x1C3FF is free in the version-2 pool: the baud parameter ends at
 * 0x1C2F3, struct plat_tick is four bytes at 0x1C300, and the fixed beacon
 * state starts at 0x1C400. Do not place this at 0x1C420: a 36-byte struct
 * there would overwrite the beacon command byte at 0x1C440. */
#define RUN_POOL       BEACON_STATUS_ADDR
#define RUN_SCRATCH    0x0001c680u   /* struct aprs_packet build buffer */
#define RUN_MAGIC      0x52554e31u   /* "RUN1" */
#define RUN_ARM_KEY    0x01u         /* MENU, id at 0x12047 while held */
#define RUN_DISARM_KEY 0x04u         /* QUICK */
#ifdef BEACON_TIMED
#define RUN_HOLD       1000u
#define RUN_INTERVAL   180000u
#define RUN_REV        BEACON_STATUS_TIMED_REV
#else
#define RUN_HOLD       1232u         /* ~1.0 s held at 1216 passes/s */
#define RUN_INTERVAL   218905u       /* 3 min at 1216.1 passes/s */
#define RUN_REV        BEACON_STATUS_REV
#endif
#define RUN_KEY_TIMEOUT   250u
#define RUN_ROUTE_TIMEOUT 250u
#define RUN_BURST_TIMEOUT 1800u      /* ms in timed builds; passes in legacy */
#define RUN_TX_REQUEST 0xfff44506u
#define RUN_ROUTE_ON   0xfff1b65au
#define RUN_ROUTE_OFF  0xfff1b545u
#define RUN_BAND       0xfff45941u
#define RUN_APRS_HZ    144390000ul   /* default APRS channel: 144.390 MHz */
#define MODULE_PTR     0x0001c00cu   /* pool spare[1]: RAM module pointer */
#define MODULE_LO      0x0001d000u   /* module region start */
#define STATUS_BLOB_MAX 0x1000u

/* asm labels gain a leading underscore, so the C names are unprefixed */
extern const uint8_t status_blob_start[], status_blob_end[];

static uint32_t operating_hz(void);
static int channel_busy(void);

#ifdef BEACON_HOST_TEST
extern unsigned char beacon_test_ram[];
/* asm labels gain a leading underscore, so the C names are unprefixed */
extern const uint8_t status_blob_start[], status_blob_end[];
static uint8_t rd8(uint32_t a) { return beacon_test_ram[a]; }
static uint16_t rd16(uint32_t a) { return *(uint16_t *)(beacon_test_ram + a); }
static uint32_t rd32(uint32_t a) { return *(uint32_t *)(beacon_test_ram + a); }
static void wr8(uint32_t a, uint8_t v) { beacon_test_ram[a] = v; }
#define RUN ((volatile struct beacon_status *)(beacon_test_ram + RUN_POOL))
#define SLOT ((volatile struct aprs_packet_slot *)(beacon_test_ram + APRS_SLOT_ADDR))
#define RUN_PACKET ((struct aprs_packet *)(beacon_test_ram + RUN_SCRATCH))
#define APRS_STATE_ ((volatile struct aprs_state *)(beacon_test_ram + BEACON_RUN_STATE_ADDR))
unsigned beacon_run_requests, beacon_run_routes, beacon_run_cleanups, beacon_run_releases;
static uint8_t band(void) { return 0; }   /* host: no stock band selector */
unsigned beacon_run_host_hz = RUN_APRS_HZ, beacon_run_host_busy;
static uint32_t operating_hz(void) { return beacon_run_host_hz; }
static int channel_busy(void) { return beacon_run_host_busy ? 1 : 0; }
static void request(uint8_t v) { if (v) ++beacon_run_requests; else ++beacon_run_releases; }
static void call(uint32_t fn)
{
    if (fn == RUN_ROUTE_ON) ++beacon_run_routes;
    if (fn == RUN_ROUTE_OFF) ++beacon_run_cleanups;
}
#else
/* noipa keeps GCC from proving these low pointers through (rx_target.c does
 * the same for its byte reads). */
static uint8_t rd8(uint32_t a) __attribute__((noipa));
static uint8_t rd8(uint32_t a) { return *(volatile uint8_t *)a; }
static uint16_t rd16(uint32_t a) __attribute__((noipa));
static uint16_t rd16(uint32_t a) { return *(volatile uint16_t *)a; }
static uint32_t rd32(uint32_t a) __attribute__((noipa));
static uint32_t rd32(uint32_t a) { return *(volatile uint32_t *)a; }
static void wr8(uint32_t a, uint8_t v) __attribute__((noipa));
static void wr8(uint32_t a, uint8_t v) { *(volatile uint8_t *)a = v; }
#define RUN ((volatile struct beacon_status *)RUN_POOL)
#define SLOT ((volatile struct aprs_packet_slot *)APRS_SLOT_ADDR)
#define RUN_PACKET ((struct aprs_packet *)RUN_SCRATCH)
#define APRS_STATE_ ((volatile struct aprs_state *)APRS_STATE_ADDRESS)
static void request(uint8_t v) { ((void (*)(uint8_t))RUN_TX_REQUEST)(v); }
static uint8_t band(void) { return ((uint8_t (*)(void))RUN_BAND)(); }
/* Pinned by tools/probe_field.py (notes/APRS-SERVICE.md, "Gates"):
 * the per-band operating word lives at 0x670 + 0x20 * band, in big-endian Hz,
 * where `band` is the same selector the stock TX path uses (FFF45941). Probe:
 * band 0 read 144.520 MHz while band 1 read 146.520 MHz, and the other
 * per-band copies (0x1F68/0x1F6C ...) are VFO working pairs, not band-indexed.
 * Anything implausible or absent is "unknown", and the gate then skips. */
static uint32_t operating_hz(void)
{
    uint8_t b = band();
    uint32_t hz;
    if (b >= 4u) return 0;
    hz = rd32(0x670u + 0x20u * b);
    return (hz >= 100000000ul && hz <= 200000000ul) ? hz : 0;
}
/* Busy reader, from the same probe series. Basis: the radio was silent with
 * SQL high (not busy) and holding MONI raised two bytes in band 0 - the byte at
 * freq+0x15 bit 7 (0x685: 00 -> 80) and freq-0x0A (0x666: 02 -> 03) - while
 * both were quiet again once released. Both bands' counterparts are read, so
 * the gate works whichever band is selected; a false "busy" only costs a slot
 * (skipped_busy), which the status page shows. */
static int channel_busy(void)
{
    /* Only bit 7 of the per-band flag is trustworthy: it rose with MONI and
     * with a carrier, and fell again on release. The neighbouring byte at
     * freq-0x0A took the values 02, 04, 05 and 03 across states, so it is not
     * used - a false "busy" there would silently silence a drive. */
    if (rd8(0x685u) & 0x80u) return 1;   /* band 0 unmuted / carrier present */
    if (rd8(0x6a5u) & 0x80u) return 1;   /* band 1 unmuted / carrier present */
    return 0;
}
static void call(uint32_t fn) { ((void (*)(void))fn)(); }
#endif
#ifndef BEACON_RUN_STATE_ADDR
#define BEACON_RUN_STATE_ADDR APRS_STATE_ADDRESS
#endif

/* Make armed state visible with no laptop: on first run, if nothing else has
 * claimed the module slot, copy the embedded status page into the module region
 * and publish it. A user-uploaded module always wins (the pointer is not ours).
 * This only affects the version page; it cannot reach the radio's RF state. */
#ifndef BEACON_TIMED
static void publish_status_module(void)
{
    const uint8_t *src = status_blob_start;
    uint32_t len = (uint32_t)(status_blob_end - status_blob_start);
    uint32_t i;
    if (rd32(MODULE_PTR) != 0u) return;          /* someone is driving the page */
    if (len < 16u || len > STATUS_BLOB_MAX) return;
    for (i = 0; i < len; ++i) wr8(MODULE_LO + i, src[i]);
    wr8(MODULE_PTR + 0u, (uint8_t)(MODULE_LO >> 24));
    wr8(MODULE_PTR + 1u, (uint8_t)(MODULE_LO >> 16));
    wr8(MODULE_PTR + 2u, (uint8_t)(MODULE_LO >> 8));
    wr8(MODULE_PTR + 3u, (uint8_t)MODULE_LO);
}
#endif
#define RUN_FREQ_TOL_HZ 200ul        /* a 12.5 kHz step is far outside this */

/* Gate helpers. Both fail closed: if the radio's own state cannot be read, the
 * slot is skipped and counted rather than keyed on an unknown channel.
 *
 * `operating_hz()` reads the selected band's VFO frequency in Hz; `channel_busy()`
 * reads the receive-busy state for that band. The addresses are pinned by the
 * bench probe recorded in notes/APRS-SERVICE.md (frequency changed 144.390 ->
 * 146.520 and squelch opened/closed while the whole block was sampled).
 * While they are 0 the gates stay disabled so a bench build cannot key on a
 * guess: RUN_APRS_HZ is still enforced once `operating_hz()` is filled in. */
#ifdef INTEGRATED_BUILD
/* Stock MIC_PTT handler FFF39DFC owns this press/release latch. */
static int voice_ptt(void)
{
    return rd8(0x11d3bu) != 0;
}
#endif

/* The same preconditions the proven module checked before it keyed. */
static int idle_ok(void)
{
#ifdef INTEGRATED_BUILD
    if (voice_ptt()) return 0;
#endif
    return !rd8(0x1c440u) && !rd8(BEACON_RUN_STATE_ADDR + 16u) &&
           !(rd8(0x12422u) & 0x80u) && !rd8(0x11fddu) &&
           !(rd8(0xe686u) & 0xf1u) && !(rd8(0xe687u) & 0x40u) &&
           rd8(0x10319u) == 0x30u && !(rd8(0xad09u) & 0x13u) &&
           !rd8(0x1400cu) && !(rd8(0xacfcu) && (rd8(0x12429u) & 0x40u));
}
static int keyed(void)
{
    return (rd8(0x12422u) & 0x80u) && (rd8(0x65cu) & 0x80u) && !rd8(0x11fddu);
}
static int route_ready(void)
{
    return (rd8(0xe686u) & 0x40u) && (rd8(0xad09u) & 0x10u) &&
           (rd8(0x8c030u) & 8u) && rd8(0x10319u) <= 15u && rd8(0x1034bu) &&
           (rd8(0x880c4u) & 0x80u) && rd16(0x88148u) == 189u &&
           rd16(0x881a8u) == 379u;
}
static int snapshot(struct aprs_input *in)
{
#ifdef INTEGRATED_BUILD
    return aprs_gps_snapshot(in, rd8);
#else
    unsigned i;
    in->state = rd8(0x13909u);
    in->mode = rd8(0x13b7eu);
    in->age_slot = rd8(0x13b7fu);
    in->age_hi = rd8(0x13b80u);
    in->age_lo = rd8(0x13b81u);
    for (i = 0; i < 12; ++i) {
        in->record[i] = rd8(0x13b8au + i);
        in->configured[i] = in->record[i];
    }
    return 1;
#endif
}
/* Build one frame from a measured fix and publish it as the staged slot. A
 * manual or absent fix builds nothing: this build never sends NOFIX. */
static int publish_measured(void)
{
    struct aprs_input in;
    struct aprs_config cfg;
    struct aprs_packet *p = RUN_PACKET;
    unsigned i, manual;
    uint16_t crc;

    if (!snapshot(&in)) return 0;
    if (aprs_position_verdict(&in, 0u, &manual) != APRS_ALLOWED || manual)
        return 0;
#ifdef INTEGRATED_BUILD
    cfg=aprs_settings_active()->packet;
#else
    aprs_config_default(&cfg);
#endif
    if (!aprs_packet_build(&in, &cfg, p) || p->verdict != APRS_ALLOWED ||
        p->manual || p->frame_len < 18u || p->symbol_count == 0u)
        return 0;
    SLOT->magic = 0;
    SLOT->staged_pass = rd32(0x1c300u);   /* freshness is measured on the platform tick */
    SLOT->symbols = p->symbol_count;
    SLOT->frame_len = (uint8_t)p->frame_len;
    SLOT->manual = 0;
    SLOT->manual_policy = 0;
    for (i = 0; i < sizeof in; ++i) ((volatile uint8_t *)&SLOT->input)[i] = ((uint8_t *)&in)[i];
    for (i = 0; i < p->frame_len; ++i) wr8(APRS_SLOT_FRAME + i, p->frame[i]);
    for (i = 0; i < (p->symbol_count + 7u) / 8u; ++i) wr8(APRS_SLOT_PACKED + i, p->packed[i]);
    crc = aprs_crc16(p->packed, (p->symbol_count + 7u) / 8u);
    SLOT->checksum_hi = (uint8_t)(crc >> 8);
    SLOT->checksum_lo = (uint8_t)crc;
    SLOT->magic = APRS_SLOT_MAGIC;
    return 1;
}
#ifdef INTEGRATED_BUILD
/* One pending opportunity; RX remains available until READY asks the coordinator
 * for ownership. A new carrier invalidates the entire clear qualification. */
static int pending_ready(uint32_t now)
{
    volatile struct beacon_status *r = RUN;
    volatile struct beacon_status_timed *t = (volatile struct beacon_status_timed *)r;
    struct aprs_input in;
    unsigned manual;
    uint32_t hz;
    uint16_t reason = WAIT_NONE;
    if (!(r->flags & BEACON_PENDING)) {
        if ((int32_t)(now - r->next_slot) < 0) return 0;
        r->flags |= BEACON_PENDING;
        t->pending_since_ms = now;
    }
    hz = operating_hz();
    if (band()!=aprs_pref_band(aprs_settings_active()))
        reason = WAIT_BAND;
    else if (!hz || (hz > RUN_APRS_HZ ? hz - RUN_APRS_HZ : RUN_APRS_HZ - hz) > RUN_FREQ_TOL_HZ)
        reason = WAIT_FREQUENCY;
    else if (!idle_ok() || !aprs_settings_tx_ok()) reason = WAIT_VOICE;
    else if (channel_busy()) reason = WAIT_CHANNEL;
    else if (!snapshot(&in) || aprs_position_verdict(&in, 0, &manual) != APRS_ALLOWED || manual)
        reason = WAIT_GPS;
    if (reason) {
        r->reserved = reason;
        r->flags &= (uint16_t)~(BEACON_CLEAR | BEACON_READY);
        return 0;
    }
    if (!(r->flags & BEACON_CLEAR)) {
        /* Timer/pass jitter supplies contention spreading, not cryptographic entropy. */
        uint32_t jitter = (now ^ r->passes * 1664525u) % 501u;
        t->clear_deadline_ms = now + 500u + jitter;
        r->flags |= BEACON_CLEAR;
    }
    if ((int32_t)(now - t->clear_deadline_ms) < 0) {
        r->reserved = WAIT_CLEAR;
        return 0;
    }
    r->flags |= BEACON_READY;
    r->reserved = WAIT_RESOURCE;
    return 1;
}
#endif
#ifdef INTEGRATED_BUILD
/* Fault recovery. Only a key timeout is pre-RF: stock never reported keyed,
 * so nothing went on the air. It retries by itself after a cooldown, capped
 * per hour, and only when AUTO was armed at the fault. Every other fault had
 * the transmitter keyed (ROUTE is entered after keyed(), so a route timeout is
 * dead carrier) and stays latched until the operator presses ARM or DISARM.
 * Nothing clears while the stock TX path, mic PTT or our modulator still
 * holds anything. */
#define RUN_RETRY_COOLDOWN 60000u
#define RUN_RETRY_WINDOW 3600000u
#define RUN_RETRY_MAX 3u
static uint32_t run_now, retry_since, retry_window;
static uint8_t retry_armed, retry_count;
static int tx_path_idle(void)
{
    return !(rd8(0x12422u) & 0x80u) && !rd8(0x11fddu) && !voice_ptt() &&
        !APRS_STATE_->active && !APRS_STATE_->draining;
}
static void clear_fault(uint32_t pass)
{
    volatile struct beacon_status *r = RUN;
    r->phase = BEACON_PHASE_IDLE; r->fault = BEACON_FAULT_NONE;
    r->started = pass; r->stall = 0;
}
static void fault_retry(uint32_t pass)
{
    volatile struct beacon_status *r = RUN;
    if (!retry_armed || r->fault != BEACON_FAULT_KEY) return;
    if ((uint32_t)(pass - retry_since) < RUN_RETRY_COOLDOWN || !tx_path_idle() ||
        !aprs_settings_tx_ok()) return;
    if (!retry_count || (uint32_t)(pass - retry_window) >= RUN_RETRY_WINDOW) {
        retry_window = pass; retry_count = 0;
    }
    if (retry_count >= RUN_RETRY_MAX) return;
    ++retry_count; retry_armed = 0;
    clear_fault(pass);
    r->armed = pass ? pass : 1u; r->next_slot = pass;
}
#endif
static void run_fault(uint8_t fault)
{
    volatile struct beacon_status *r = RUN;
#ifdef INTEGRATED_BUILD
    retry_armed = r->armed && fault == BEACON_FAULT_KEY;
    retry_since = run_now;
#endif
    /* Leave the radio in a known state: abort modulation, drop the route. */
    if (APRS_STATE_->active || APRS_STATE_->draining) aprs_fixed_abort();
#ifdef INTEGRATED_BUILD
    if (r->phase == BEACON_PHASE_ROUTE || r->phase == BEACON_PHASE_STREAM)
        call(RUN_ROUTE_OFF);
    if (!voice_ptt()) request(0);
#else
    call(RUN_ROUTE_OFF);
    request(0);
#endif
    r->phase = BEACON_PHASE_FAULT;
    r->fault = fault;
    r->armed = 0;
#ifdef INTEGRATED_BUILD
    r->flags &= (uint16_t)~(BEACON_PENDING | BEACON_CLEAR | BEACON_READY | BEACON_MANUAL);
    r->reserved = WAIT_NONE;
#endif
}
#ifdef INTEGRATED_BUILD
static void interrupt_beacon(uint32_t now, int voice)
{
    volatile struct beacon_status *r = RUN;
    if (APRS_STATE_->active || APRS_STATE_->draining) aprs_fixed_abort();
    if (r->phase != BEACON_PHASE_REQUEST) call(RUN_ROUTE_OFF);
    /* The stock mic handler owns the shared request while PTT is held. */
    if (!voice) request(0);
    SLOT->magic = 0;
    r->flags &= (uint16_t)~(BEACON_PENDING | BEACON_CLEAR | BEACON_READY);
    r->flags |= BEACON_INTERRUPTED;
    r->reserved = voice ? WAIT_VOICE : WAIT_GPS;
    r->started = now;
    r->phase = BEACON_PHASE_RELEASE;
}
#endif

static void key_watch(uint32_t pass)
{
    volatile struct beacon_status *r = RUN;
#ifdef INTEGRATED_BUILD
    /* Until front-panel namespaces are live-qualified, only the explicit
     * service command can arm TX. A touch with MENU's id must never arm it. */
    uint8_t cmd = rd8(0x1c3f8u);
    if (cmd) wr8(0x1c3f8u, 0);
    /* An explicit ARM or DISARM acknowledges a latched fault once TX is idle. */
    if ((cmd == 'A' || cmd == 'D') && r->phase == BEACON_PHASE_FAULT && tx_path_idle())
        clear_fault(pass);
    if (cmd == 'D') retry_armed = 0;
    if (cmd == 'A' && r->phase != BEACON_PHASE_FAULT && aprs_settings_tx_ok()) {
        r->armed = pass ? pass : 1u; r->next_slot = pass;
    } else if (cmd == 'D') {
        r->armed = 0;
        r->flags &= (uint16_t)~(BEACON_PENDING | BEACON_CLEAR | BEACON_READY | BEACON_MANUAL);
        r->reserved=WAIT_NONE;
    } else if (cmd == 'N' && r->phase==BEACON_PHASE_IDLE && aprs_settings_tx_ok() &&
               (!r->frames || (uint32_t)(pass-((volatile struct beacon_status_timed *)r)->last_tx_ms)>=30000u)) {
        r->flags |= BEACON_MANUAL;
        r->next_slot=pass;
    }
#else
    /* Head key events, measured on 1.34 (work/bench/keys.log): the pair at
     * 0x12046/0x12047 reads `01 <id>` while a key is down, `06 <id>` on the
     * transitions inside a long hold, and `00 00` once released. MAIN-LINK's
     * older "1D <key>" reading does not reproduce on this build. So: non-zero
     * means held, and only the id decides which key. */
    uint8_t code = rd8(0x12046u), id = rd8(0x12047u);
    if (code == 0u) { r->key = 0; r->held = 0; r->key_acted = 0; return; }
    if (id != r->key) {
        r->key = id; r->held = 1; r->key_acted = 0;
#ifdef BEACON_TIMED
        ((volatile struct beacon_status_timed *)r)->key_started_ms = pass;
#endif
        return;
    }
#ifdef BEACON_TIMED
    {
        uint32_t held = pass - ((volatile struct beacon_status_timed *)r)->key_started_ms;
        r->held = held > 0xffffu ? 0xffffu : (uint16_t)held;
    }
#else
    if (r->held < 0xffffu) ++r->held;
#endif
    if (r->held < RUN_HOLD || r->key_acted) return;
    r->key_acted = 1;
    if (id == RUN_ARM_KEY && !r->armed && r->phase != BEACON_PHASE_FAULT) {
        r->armed = pass ? pass : 1u;
        r->next_slot = pass;              /* first slot immediately, as feedback */
    } else if (id == RUN_DISARM_KEY) {
        r->armed = 0;
    }
#endif
}
#define PLAT_ARMED_ADDR  0x0001c000u
#define PLAT_ARMED_MAGIC 0x4e49374fu   /* "NI7O": written by plat_arm after the QUICK check */

#ifdef BEACON_TIMED
void aprs_run_step_at(uint32_t now_ms, unsigned clock_ok, unsigned tx_permitted)
#else
void aprs_run_step(void)
#endif
{
    volatile struct beacon_status *r = RUN;
    uint32_t pass, count;

    /* Platform gate (REVIEW-1.32 item 4): plat_entry clears 0x1C000 on every
     * reset and plat_arm sets it only after the update check returns, so a
     * warm reset can never act on stale runner state before it is reset. This
     * must stay the first thing the step does: no state is read or written
     * before it. */
    if (rd32(PLAT_ARMED_ADDR) != PLAT_ARMED_MAGIC) return;

    if (r->magic != RUN_MAGIC || r->rev != RUN_REV) {
        r->magic = 0;
        r->passes = 0; r->armed = 0; r->next_slot = 0; r->started = 0;
        r->last_isr = 0; r->frames = 0; r->skipped = 0;
        r->phase = BEACON_PHASE_IDLE; r->fault = BEACON_FAULT_NONE;
        r->key = 0; r->key_acted = 0; r->held = 0; r->stall = 0;
        r->skipped_freq = 0; r->skipped_busy = 0;
        r->interval = RUN_INTERVAL; r->freq_hz = RUN_APRS_HZ;
        r->flags = 0; r->last_skip_freq = 0; r->last_skip_busy = 0;
        r->reserved = 0;
#ifdef INTEGRATED_BUILD
        run_now = retry_since = retry_window = 0; retry_armed = retry_count = 0;
#endif
        r->rev = RUN_REV;
#ifdef BEACON_TIMED
        ((volatile struct beacon_status_timed *)r)->now_ms = now_ms;
        ((volatile struct beacon_status_timed *)r)->key_started_ms = now_ms;
        ((volatile struct beacon_status_timed *)r)->progress_ms = now_ms;
        ((volatile struct beacon_status_timed *)r)->pending_since_ms = 0;
        ((volatile struct beacon_status_timed *)r)->clear_deadline_ms = 0;
        ((volatile struct beacon_status_timed *)r)->last_tx_ms = 0;
#endif
        r->magic = BEACON_STATUS_MAGIC;     /* publish last */
#ifndef BEACON_TIMED
        publish_status_module();
#endif
    }
    pass = ++r->passes;
#ifdef BEACON_TIMED
    ((volatile struct beacon_status_timed *)r)->now_ms = now_ms;
    if (!clock_ok || tx_permitted == SERVICE_TX_RESOURCE_FAULT) {
        uint8_t fault = !clock_ok ? BEACON_FAULT_CLOCK : BEACON_FAULT_RX;
#ifdef INTEGRATED_BUILD
        /* Drop, never defer, a command pressed now: a queued ARM must not
         * clear the fault and arm unattended when the clock recovers. */
        if (rd8(0x1c3f8u)) wr8(0x1c3f8u, 0);
#endif
        if (r->phase != BEACON_PHASE_FAULT) {
            if (r->phase != BEACON_PHASE_IDLE) run_fault(fault);
            else {
                r->armed = 0; r->phase = BEACON_PHASE_FAULT; r->fault = fault;
#ifdef INTEGRATED_BUILD
                r->flags &= (uint16_t)~(BEACON_PENDING | BEACON_CLEAR | BEACON_READY | BEACON_MANUAL);
                r->reserved = WAIT_NONE;
#endif
            }
        }
        return;
    }
    pass = now_ms;
#endif
#ifdef INTEGRATED_BUILD
    run_now = pass;
#endif
    key_watch(pass);
#ifdef INTEGRATED_BUILD
    if (r->phase == BEACON_PHASE_FAULT) fault_retry(pass);
#endif
    if (r->phase == BEACON_PHASE_FAULT) return;
#ifdef INTEGRATED_BUILD
    if (!r->armed && !(r->flags & BEACON_MANUAL)) {
        r->flags &= (uint16_t)~(BEACON_PENDING | BEACON_CLEAR | BEACON_READY | BEACON_MANUAL);
        r->reserved = WAIT_NONE;
    }
#endif
#ifdef INTEGRATED_BUILD
    r->interval=(uint32_t)aprs_settings_active()->interval_s*1000u;
    if (!r->armed && !(r->flags & BEACON_MANUAL) && r->phase == BEACON_PHASE_IDLE) return;
#else
    if (!r->armed && r->phase == BEACON_PHASE_IDLE) return;
#endif

#ifdef INTEGRATED_BUILD
    if (r->phase >= BEACON_PHASE_REQUEST && r->phase <= BEACON_PHASE_STREAM &&
        voice_ptt()) {
        interrupt_beacon(pass, 1);
        return;
    }
#endif

    switch (r->phase) {
    case BEACON_PHASE_IDLE:
#ifdef INTEGRATED_BUILD
        if (!pending_ready(pass)) return;
        if (tx_permitted != SERVICE_TX_ALLOWED) return;
        /* Fresh snapshot and all gates are checked again after RX acknowledges stop. */
        if (!publish_measured()) {
            r->reserved = WAIT_GPS;
            r->flags &= (uint16_t)~(BEACON_CLEAR | BEACON_READY);
            return;
        }
        {
        uint32_t hz = operating_hz();
        if (!idle_ok() || !aprs_settings_tx_ok() || band()!=aprs_pref_band(aprs_settings_active()) || channel_busy() || !hz ||
            (hz > RUN_APRS_HZ ? hz - RUN_APRS_HZ : RUN_APRS_HZ - hz) > RUN_FREQ_TOL_HZ) {
            SLOT->magic = 0;
            r->flags &= (uint16_t)~(BEACON_CLEAR | BEACON_READY);
            return;
        }
        }
        r->flags &= (uint16_t)~(BEACON_PENDING | BEACON_CLEAR | BEACON_READY);
        r->reserved = WAIT_NONE;
#else
#ifdef BEACON_TIMED
        /* A failed pause acknowledgement cannot be bypassed by arming or a
         * due slot. Keep the slot due; do not consume it while RX still owns AD2. */
        if (tx_permitted != SERVICE_TX_ALLOWED) return;
#endif
        if ((int32_t)(pass - r->next_slot) < 0) return;
        r->next_slot = pass + RUN_INTERVAL;
        r->last_skip_freq = 0; r->last_skip_busy = 0;
        r->flags &= (uint16_t)~(BEACON_FLAG_LAST_FREQ | BEACON_FLAG_LAST_BUSY);
        if (!idle_ok()) return;
        /* Gate 1: the selected band must be on the APRS channel, so an armed
         * radio on a repeater or a calling channel never carries APRS. */
        {
            uint32_t hz = operating_hz();
            /* Compare against the compile-time constant, never the RAM copy:
             * r->freq_hz is for display, and a zeroed or corrupted copy must
             * not open the gate (fail closed). */
            if (hz == 0 || (hz > RUN_APRS_HZ ? hz - RUN_APRS_HZ : RUN_APRS_HZ - hz) > RUN_FREQ_TOL_HZ) {
                if (r->skipped < 0xffffu) ++r->skipped;
                if (r->skipped_freq < 0xffffu) ++r->skipped_freq;
                r->last_skip_freq = 1;
                r->flags |= BEACON_FLAG_LAST_FREQ;
                return;
            }
            r->flags |= BEACON_FLAG_FREQ_GATE;
        }
        /* Gate 2: never key over an open squelch; the slot is dropped, not
         * deferred, so the next attempt is one interval later. */
        if (channel_busy()) {
            if (r->skipped < 0xffffu) ++r->skipped;
            if (r->skipped_busy < 0xffffu) ++r->skipped_busy;
            r->last_skip_busy = 1;
            r->flags |= BEACON_FLAG_LAST_BUSY | BEACON_FLAG_BUSY_GATE;
            return;
        }
        if (!publish_measured()) { if (r->skipped < 0xffffu) ++r->skipped; return; }
#endif
        r->started = pass;
        request(1);
        r->phase = BEACON_PHASE_REQUEST;
        return;
    case BEACON_PHASE_REQUEST:
        request(1);
        if (keyed()) { call(RUN_ROUTE_ON); r->started = pass; r->phase = BEACON_PHASE_ROUTE; return; }
        if ((uint32_t)(pass - r->started) > RUN_KEY_TIMEOUT) run_fault(BEACON_FAULT_KEY);
        return;
    case BEACON_PHASE_ROUTE:
        request(1);
        if (!keyed()) { run_fault(BEACON_FAULT_TX_LOST); return; }
        if (route_ready()) {
#ifdef INTEGRATED_BUILD
            if ((!r->armed && !(r->flags & BEACON_MANUAL)) || !publish_measured()) {
                interrupt_beacon(pass, 0);
                return;
            }
            if (!aprs_dynamic_begin_fresh(band())) {
#else
            if (!aprs_dynamic_begin(band())) {
#endif
                run_fault(BEACON_FAULT_ARM);
                return;
            }
#ifdef INTEGRATED_BUILD
            r->flags &= (uint16_t)~BEACON_MANUAL;
#endif
            r->last_isr = rd32(APRS_STATE_ADDRESS + 4u);
            r->stall = 0;
            r->started = pass;
#ifdef BEACON_TIMED
            ((volatile struct beacon_status_timed *)r)->progress_ms = pass;
#endif
            r->phase = BEACON_PHASE_STREAM;
            return;
        }
        if ((uint32_t)(pass - r->started) > RUN_ROUTE_TIMEOUT) run_fault(BEACON_FAULT_ROUTE);
        return;
    case BEACON_PHASE_STREAM:
        request(1);
        if (!keyed() || APRS_STATE_->tx_lost) { run_fault(BEACON_FAULT_TX_LOST); return; }
        /* Absolute bound independent of ISR progress, for legacy and timed
         * builds alike. A faulty but advancing ISR must not hold PTT forever. */
        if ((uint32_t)(pass - r->started) >= RUN_BURST_TIMEOUT) {
            run_fault(BEACON_FAULT_DEADLINE);
            return;
        }
        if (APRS_STATE_->done && !APRS_STATE_->active) {
            SLOT->magic = 0;                 /* a spent slot is never re-armed */
            call(RUN_ROUTE_OFF);
            request(0);
            r->started = pass;
            r->phase = BEACON_PHASE_RELEASE;
            if (r->frames < 0xffffu) ++r->frames;
            return;
        }
        count = rd32(APRS_STATE_ADDRESS + 4u);
        if (count != r->last_isr) {
            r->last_isr = count; r->stall = 0;
#ifdef BEACON_TIMED
            ((volatile struct beacon_status_timed *)r)->progress_ms = pass;
#endif
        }
#ifdef BEACON_TIMED
        else {
            uint32_t stalled = pass - ((volatile struct beacon_status_timed *)r)->progress_ms;
            r->stall = stalled > 0xffffu ? 0xffffu : (uint16_t)stalled;
            if (stalled >= (count == 0u ? 150u : 20u)) run_fault(BEACON_FAULT_STALL);
        }
#else
        else if (++r->stall >= (count == 0u ? 160u : 8u)) run_fault(BEACON_FAULT_STALL);
#endif
        return;
    case BEACON_PHASE_RELEASE:
        /* While the mic owns the shared request, leave release to stock. */
#ifdef INTEGRATED_BUILD
        if (voice_ptt()) {
            r->started = pass;
            return;
        }
#endif
        request(0);
        if (!(rd8(0x12422u) & 0x80u)
#ifdef INTEGRATED_BUILD
            && !rd8(0x11fddu)
#endif
        ) {
            r->phase = BEACON_PHASE_IDLE;
#ifdef INTEGRATED_BUILD
            if (r->flags & BEACON_INTERRUPTED) {
                r->flags &= (uint16_t)~BEACON_INTERRUPTED;
                r->next_slot = pass + 1000u;
            } else {
                r->next_slot = pass + r->interval;
                ((volatile struct beacon_status_timed *)r)->last_tx_ms = pass;
            }
#endif
        }
        else if ((uint32_t)(pass - r->started) > RUN_BURST_TIMEOUT) run_fault(BEACON_FAULT_DEADLINE);
        return;
    default:
        r->phase = BEACON_PHASE_IDLE;
    }
}
