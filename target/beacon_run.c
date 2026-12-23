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
#include "service/packet_slot.h"
#include "beacon_status.h"
#include "service/runner.h"
#include "aprs_gps.h"
#include "aprs_motion.h"
#include "aprs_channel.h"
#include "settings/runtime.h"
#ifdef COMPANION
#include "aprs_message.h"
#include "link_msg.h"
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
#define RUN_HOLD       1000u
#define RUN_INTERVAL   180000u
#define RUN_REV        BEACON_STATUS_TIMED_REV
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
static uint32_t run_now;

#ifdef BEACON_HOST_TEST
extern unsigned char beacon_test_ram[];
/* asm labels gain a leading underscore, so the C names are unprefixed */
extern const uint8_t status_blob_start[], status_blob_end[];
static uint8_t rd8(uint32_t a) { return beacon_test_ram[a]; }
static uint16_t rd16(uint32_t a) { return *(uint16_t *)(beacon_test_ram + a); }
static uint32_t rd32(uint32_t a) { return *(uint32_t *)(beacon_test_ram + a); }
static void wr8(uint32_t a, uint8_t v) { beacon_test_ram[a] = v; }
#define RUN ((volatile struct beacon_status *)(beacon_test_ram + RUN_POOL))
#define MOTION ((volatile struct aprs_motion *)(beacon_test_ram + APRS_MOTION_ADDR))
#define SLOT ((volatile struct aprs_packet_slot *)(beacon_test_ram + APRS_SLOT_ADDR))
#define RUN_PACKET ((struct aprs_packet *)(beacon_test_ram + RUN_SCRATCH))
#define APRS_STATE_ ((volatile struct aprs_state *)(beacon_test_ram + BEACON_RUN_STATE_ADDR))
unsigned beacon_run_requests, beacon_run_routes, beacon_run_cleanups, beacon_run_releases;
static uint8_t beacon_run_host_band;
static uint8_t band(void) { return beacon_run_host_band; }
unsigned beacon_run_host_hz = RUN_APRS_HZ, beacon_run_host_busy;
static uint32_t beacon_run_host_tx_hz = RUN_APRS_HZ;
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
#define MOTION ((volatile struct aprs_motion *)APRS_MOTION_ADDR)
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
    if (b >= 2u) return 0;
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
#ifdef COMPANION
#ifdef BEACON_HOST_TEST
#define MSG_RAM(a) (beacon_test_ram + (a))
#else
#define MSG_RAM(a) ((uint8_t *)(a))
#endif
#define MSG_STATE ((struct link_msg_state *)MSG_RAM(LINK_MSG_STATE_ADDR))
#define MSG_BOX ((volatile struct link_msg_box *)MSG_RAM(LINK_MSG_BOX_ADDR))
#define MSG_MIN_GAP_MS 5000u   /* after our own last transmission */
#endif

/* Make armed state visible with no laptop: on first run, if nothing else has
 * claimed the module slot, copy the embedded status page into the module region
 * and publish it. A user-uploaded module always wins (the pointer is not ours).
 * This only affects the version page; it cannot reach the radio's RF state. */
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
/* Stock MIC_PTT handler FFF39DFC owns this press/release latch. */
static int voice_ptt(void)
{
    return rd8(0x11d3bu) != 0;
}

/* The same preconditions the proven module checked before it keyed. */
static int idle_ok(void)
{
    if (voice_ptt()) return 0;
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
    return aprs_gps_snapshot(in, rd8);
}
/* SmartBeaconing (MENU > APRS, off by default). The saved interval is the
 * slowest rate while moving. Stopped decays to 30 minutes, 60 mph and faster
 * beacons every 90 s, and speeds between scale with distance. A turn beacons
 * at once, no sooner than 30 s after the last transmission. */
#define SMART_STOPPED_MS 1800000u
#define SMART_FAST_MS 90000u
#define SMART_FAST_KNOTS 52u
#define SMART_TURN_MS 30000u
#define SMART_TURN_DEG 28u
#define SMART_TURN_SLOPE 226u   /* extra degrees = slope / knots */
static int smart_moving(uint32_t now)
{
    return aprs_pref_smart(aprs_settings_active()) && MOTION->valid == 1u &&
        (uint32_t)(now - MOTION->at) < APRS_MOTION_FRESH_MS && MOTION->speed_knots >= APRS_MOTION_SLOW;
}
static uint32_t beacon_interval(uint32_t now)
{
    uint32_t fixed = (uint32_t)aprs_settings_active()->interval_s * 1000u, scaled;
    unsigned knots;
    /* Without a fresh estimate nothing is known about motion: fixed rate. */
    if (!aprs_pref_smart(aprs_settings_active()) || MOTION->valid != 1u ||
        (uint32_t)(now - MOTION->at) >= APRS_MOTION_FRESH_MS) return fixed;
    if (!smart_moving(now)) return fixed > SMART_STOPPED_MS ? fixed : SMART_STOPPED_MS;
    knots = MOTION->speed_knots;
    scaled = knots >= SMART_FAST_KNOTS ? SMART_FAST_MS : SMART_FAST_MS * SMART_FAST_KNOTS / knots;
    return scaled < fixed ? scaled : fixed;
}
static int smart_turn(uint32_t now)
{
    unsigned turn, course = MOTION->course, last = MOTION->tx_course;
    if (!smart_moving(now) || last == APRS_NO_COURSE || last > 360u || course > 360u) return 0;
    turn = course > last ? course - last : last - course;
    if (turn > 180u) turn = 360u - turn;
    return turn >= SMART_TURN_DEG + SMART_TURN_SLOPE / MOTION->speed_knots;
}
/* Move the next slot as speed changes. Only a slot that follows a completed
 * transmission of this arming moves; one that is due, retrying or pending is
 * left alone, so every gate and the clear-channel wait still apply. */
static void smart_schedule(uint32_t now)
{
    volatile struct beacon_status *r = RUN;
    uint32_t last = ((volatile struct beacon_status_timed *)r)->last_tx_ms;
    if (!r->armed || !aprs_pref_smart(aprs_settings_active()) || !r->frames ||
        r->phase != BEACON_PHASE_IDLE || (int32_t)(last - r->armed) < 0 ||
        (r->flags & (BEACON_PENDING | BEACON_MANUAL | BEACON_MESSAGE)) ||
        (int32_t)(r->next_slot - now) <= 1000) return;
    r->next_slot = smart_turn(now) && (uint32_t)(now - last) >= SMART_TURN_MS ? now : last + r->interval;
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
    cfg=aprs_settings_active()->packet;
    i = smart_moving(run_now);
    if (!aprs_packet_build_moving(&in, &cfg, i ? MOTION->course : 0u, i ? MOTION->speed_knots : 0u, p) ||
        p->verdict != APRS_ALLOWED ||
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
/* Never claim the stock TX selector. Match the requested side at key-up and
 * the actual TX side/frequency before the audio route opens. FFF45354 derives
 * AB0 from the selected working record and its duplex offset. */
static uint8_t request_owner;

static int tx_owner_valid(void)
{
    return aprs_owner < 2u && aprs_tx_allowed(aprs_channel);
}

static int tx_channel_valid(uint32_t rx_hz)
{
    uint32_t work = 0x122a1u + 0x39u * aprs_owner;
    return tx_owner_valid() && aprs_tuned(aprs_channel, rx_hz) &&
        !rd8(work + 9u) && !(rd8(work + 8u) & 0x0fu) &&
        !(rd8(work + 12u) & 0x0cu) && !(rd8(0x1397fu + aprs_owner) & 0x40u);
}

static int keyed_on_owner(void)
{
#ifdef BEACON_HOST_TEST
    uint32_t hz = beacon_run_host_tx_hz;
#else
    uint32_t hz = rd32(0xab0u);
#endif
    return aprs_owner == request_owner && tx_owner_valid() &&
        ((rd8(0x11fdfu) >> 1) & 1u) == request_owner && aprs_tuned(aprs_channel, hz);
}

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
    if (!tx_owner_valid() || aprs_owner != request_owner || band() != aprs_owner)
        reason = WAIT_BAND;
    else if (!tx_channel_valid(hz))
        reason = WAIT_FREQUENCY;
    else if (!idle_ok() || !aprs_settings_tx_ok()) reason = WAIT_VOICE;
    else if (channel_busy()) reason = WAIT_CHANNEL;
    else if (!(r->flags & BEACON_MESSAGE) &&
             (!snapshot(&in) || aprs_position_verdict(&in, 0, &manual) != APRS_ALLOWED || manual))
        reason = WAIT_GPS;   /* a phone message carries no position */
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
#ifdef COMPANION
/* Phone APRS messaging (target/link_msg.h, notes/LINK.md "Phone messaging").
 * The mailbox is module memory: read it only while a RAM module owns the
 * window. update-entry and other utilities run with no module loaded. */
static int msg_module_loaded(void)
{
    if (rd32(MODULE_PTR) != MODULE_LO) return 0;
    return rd8(MODULE_LO) == 'R' && rd8(MODULE_LO + 1u) == 'M' &&
        ((rd8(MODULE_LO + 2u) == 'O' && rd8(MODULE_LO + 3u) == 'D') ||
         (rd8(MODULE_LO + 2u) == 'U' && rd8(MODULE_LO + 3u) == '1'));
}
static int msg_box_live(void)
{
    return msg_module_loaded() && MSG_BOX->magic == LINK_MSG_BOX_MAGIC;
}
static void msg_copy(struct link_msg_req *q)
{
    unsigned i;
    for (i = 0; i < sizeof *q; ++i) ((uint8_t *)q)[i] = ((volatile uint8_t *)&MSG_BOX->req)[i];
}
/* The message in flight is over: report it once, never retry it ourselves. */
static void msg_finish(uint8_t state, uint8_t result)
{
    struct link_msg_state *m = MSG_STATE;
    RUN->flags &= (uint16_t)~BEACON_MESSAGE;
    if (!m->active) return;
    m->active = 0;
    if (state == LINK_BOX_SENT) { if (m->sent < 0xffu) ++m->sent; }
    else aprs_message_forget(m, m->hash);   /* its retry is not a duplicate */
    if (msg_box_live() && MSG_BOX->req_id == m->req_id && MSG_BOX->state == LINK_BOX_ACCEPTED) {
        MSG_BOX->result = result;
        MSG_BOX->state = state;
    }
}
static void msg_reject(uint8_t result)
{
    MSG_BOX->result = result;
    MSG_BOX->state = LINK_BOX_REJECTED;
    if (MSG_STATE->rejected < 0xffu) ++MSG_STATE->rejected;
}
/* Consume one offer per step. Every check is repeated here, whatever the
 * module or the XIAO decided: authorization, CRC, fields, identity, an idle
 * runner with a valid APRS TX owner, duplicates and rate. */
static void msg_poll(uint32_t now)
{
    volatile struct beacon_status *r = RUN;
    volatile struct beacon_status_timed *tm = (volatile struct beacon_status_timed *)r;
    struct link_msg_state *m = MSG_STATE;
    struct link_msg_req q;
    struct aprs_call src;
    unsigned code;
    uint32_t h;
    if (m->magic != LINK_MSG_STATE_MAGIC) aprs_message_gate_reset(m, now);
    if (m->authorized && !aprs_message_authorized(m, now)) m->authorized = 0; /* expired */
    if (m->active && r->phase == BEACON_PHASE_IDLE &&
        (!m->authorized || !(r->flags & BEACON_MESSAGE) || !msg_box_live() || MSG_BOX->req_id != m->req_id ||
         MSG_BOX->state != LINK_BOX_ACCEPTED)) {
        /* Cancelled while queued: flags cleared elsewhere, module unloaded, or
         * the mailbox no longer holds the request we accepted. A module that
         * overwrote it broke the protocol: its new offer is refused too, so a
         * queued message can never be swapped for another one. */
        int replaced = msg_box_live() && MSG_BOX->state == LINK_BOX_OFFERED;
        msg_finish(LINK_BOX_FAILED, LINK_MSG_CANCELLED);
        r->flags &= (uint16_t)~(BEACON_PENDING | BEACON_CLEAR | BEACON_READY);
        r->reserved = WAIT_NONE;
        if (replaced) { msg_reject(LINK_MSG_BUSY); return; }
    }
    if (!msg_box_live() || MSG_BOX->state != LINK_BOX_OFFERED) return;
    if (!aprs_message_authorized(m, now)) { msg_reject(LINK_MSG_UNAUTHORIZED); return; }
    msg_copy(&q);
    if (MSG_BOX->crc != aprs_message_crc(&q)) { msg_reject(LINK_MSG_INVALID); return; }
    code = aprs_message_validate(&q, &aprs_settings_active()->packet.source, &src);
    if (code != LINK_MSG_OK) { msg_reject((uint8_t)code); return; }
    if (m->active || r->phase != BEACON_PHASE_IDLE ||
        (r->flags & (BEACON_PENDING | BEACON_MANUAL | BEACON_MESSAGE)) ||
        !tx_owner_valid() || !aprs_settings_tx_ok()) { msg_reject(LINK_MSG_BUSY); return; }
    if (r->frames && (uint32_t)(now - tm->last_tx_ms) < MSG_MIN_GAP_MS) { msg_reject(LINK_MSG_RATE); return; }
    h = aprs_message_hash(&q);
    code = aprs_message_admit(m, h, now);
    if (code != LINK_MSG_OK) { msg_reject((uint8_t)code); return; }
    aprs_message_remember(m, h, now);
    m->active = 1;
    m->hash = h;
    m->req_id = MSG_BOX->req_id;
    MSG_BOX->result = LINK_MSG_OK;
    MSG_BOX->state = LINK_BOX_ACCEPTED;
    request_owner = aprs_owner;
    r->flags |= BEACON_MESSAGE;
    r->next_slot = now;
}
/* Build the accepted message into the staged slot. It is re-read and re-checked
 * against what was accepted (CRC, hash) every time, as publish_measured re-reads
 * the fix; a changed mailbox builds nothing. */
static int publish_message(void)
{
    struct link_msg_state *m = MSG_STATE;
    struct link_msg_req q;
    struct aprs_config cfg;
    struct aprs_packet *p = RUN_PACKET;
    unsigned i;
    uint16_t crc;
    if (!m->active || !msg_box_live() || MSG_BOX->req_id != m->req_id ||
        MSG_BOX->state != LINK_BOX_ACCEPTED) return 0;
    msg_copy(&q);
    if (MSG_BOX->crc != aprs_message_crc(&q) || aprs_message_hash(&q) != m->hash) return 0;
    cfg = aprs_settings_active()->packet;
    if (!aprs_message_build(&q, &cfg, p) || p->verdict != APRS_ALLOWED ||
        p->frame_len < 18u || p->symbol_count == 0u) return 0;
    SLOT->magic = 0;
    SLOT->staged_pass = rd32(0x1c300u);
    SLOT->symbols = p->symbol_count;
    SLOT->frame_len = (uint8_t)p->frame_len;
    SLOT->manual = 0;
    SLOT->manual_policy = APRS_SLOT_MESSAGE;
    for (i = 0; i < sizeof SLOT->input; ++i) ((volatile uint8_t *)&SLOT->input)[i] = 0;
    for (i = 0; i < p->frame_len; ++i) wr8(APRS_SLOT_FRAME + i, p->frame[i]);
    for (i = 0; i < (p->symbol_count + 7u) / 8u; ++i) wr8(APRS_SLOT_PACKED + i, p->packed[i]);
    crc = aprs_crc16(p->packed, (p->symbol_count + 7u) / 8u);
    SLOT->checksum_hi = (uint8_t)(crc >> 8);
    SLOT->checksum_lo = (uint8_t)crc;
    SLOT->magic = APRS_SLOT_MAGIC;
    return 1;
}
static int publish_next(void)
{
    return (RUN->flags & BEACON_MESSAGE) ? publish_message() : publish_measured();
}
#else
static int publish_next(void) { return publish_measured(); }
#endif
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
static uint32_t retry_since, retry_window;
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
    if (!tx_owner_valid() || request_owner != aprs_owner) {
        retry_armed = 0;
        return;
    }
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
static void run_fault(uint8_t fault)
{
    volatile struct beacon_status *r = RUN;
    retry_armed = r->armed && fault == BEACON_FAULT_KEY;
    retry_since = run_now;
    /* Leave the radio in a known state: abort modulation, drop the route. */
    if (APRS_STATE_->active || APRS_STATE_->draining) aprs_fixed_abort();
    if (r->phase == BEACON_PHASE_ROUTE || r->phase == BEACON_PHASE_STREAM)
        call(RUN_ROUTE_OFF);
    if (!voice_ptt()) request(0);
    r->phase = BEACON_PHASE_FAULT;
    r->fault = fault;
    r->armed = 0;
#ifdef COMPANION
    msg_finish(LINK_BOX_FAILED, LINK_MSG_CANCELLED);
    MSG_STATE->authorized = 0;   /* a fault ends phone messaging until 'M' again */
#endif
    r->flags &= (uint16_t)~(BEACON_PENDING | BEACON_CLEAR | BEACON_READY | BEACON_MANUAL | BEACON_MESSAGE);
    r->reserved = WAIT_NONE;
}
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
#ifdef COMPANION
    msg_finish(LINK_BOX_FAILED, LINK_MSG_INTERRUPTED);
#endif
    r->started = now;
    r->phase = BEACON_PHASE_RELEASE;
}

static void key_watch(uint32_t pass)
{
    volatile struct beacon_status *r = RUN;
    /* Until front-panel namespaces are live-qualified, only the explicit
     * service command can arm TX. A touch with MENU's id must never arm it. */
    uint8_t cmd = rd8(0x1c3f8u);
    if (cmd) wr8(0x1c3f8u, 0);
    /* An explicit ARM or DISARM acknowledges a latched fault once TX is idle. */
    if ((cmd == 'A' || cmd == 'D') && r->phase == BEACON_PHASE_FAULT && tx_path_idle())
        clear_fault(pass);
    if (cmd == 'D') retry_armed = 0;
#ifdef COMPANION
    /* 'M' is local authorization for phone messaging: written over the debug
     * cable (tools/link0.py msg-auth) or by the radio's own MENU > Modchip
     * page, never by the link module or the phone. It lasts LINK_MSG_AUTH_MS;
     * 'm' (that page), DISARM, a fault or a restart ends it. */
    if (MSG_STATE->magic != LINK_MSG_STATE_MAGIC) aprs_message_gate_reset(MSG_STATE, pass);
    if (cmd == 'M' && r->phase != BEACON_PHASE_FAULT && tx_owner_valid() && aprs_settings_tx_ok()) {
        MSG_STATE->authorized = 1;
        MSG_STATE->auth_until_ms = pass + LINK_MSG_AUTH_MS;
    }
    if (cmd == 'D' || cmd == 'm') {   /* 'm' ends messaging and leaves AUTO as it is */
        MSG_STATE->authorized = 0;
        if (r->phase == BEACON_PHASE_IDLE) msg_finish(LINK_BOX_FAILED, LINK_MSG_CANCELLED);
    }
#endif
    if (!tx_owner_valid() || request_owner != aprs_owner) {
        retry_armed = 0;
        r->armed = 0;
        r->flags &= (uint16_t)~(BEACON_PENDING | BEACON_CLEAR | BEACON_READY | BEACON_MANUAL | BEACON_MESSAGE);
        r->reserved = WAIT_NONE;
    }
    if (cmd == 'A' && r->phase == BEACON_PHASE_IDLE && tx_owner_valid() && aprs_settings_tx_ok()) {
        request_owner = aprs_owner;
        r->armed = pass ? pass : 1u; r->next_slot = pass;
    } else if (cmd == 'D') {
        r->armed = 0;
        r->flags &= (uint16_t)~(BEACON_PENDING | BEACON_CLEAR | BEACON_READY | BEACON_MANUAL | BEACON_MESSAGE);
        r->reserved=WAIT_NONE;
    } else if (cmd == 'N' && r->phase==BEACON_PHASE_IDLE && !(r->flags & BEACON_MESSAGE) &&
               tx_owner_valid() && aprs_settings_tx_ok() &&
               (!r->frames || (uint32_t)(pass-((volatile struct beacon_status_timed *)r)->last_tx_ms)>=30000u)) {
        request_owner = aprs_owner;
        r->flags |= BEACON_MANUAL;
        r->next_slot=pass;
    }
}
#define PLAT_ARMED_ADDR  0x0001c000u
#define PLAT_ARMED_MAGIC 0x4e49374fu   /* "NI7O": written by plat_arm after the QUICK check */

void aprs_run_step_at(uint32_t now_ms, unsigned clock_ok, unsigned tx_permitted)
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
        run_now = retry_since = retry_window = 0; retry_armed = retry_count = 0;
        request_owner = APRS_NONE;
#ifdef COMPANION
        aprs_message_gate_reset(MSG_STATE, now_ms);   /* restart: unauthorized, nothing in flight */
#endif
        r->rev = RUN_REV;
        ((volatile struct beacon_status_timed *)r)->now_ms = now_ms;
        ((volatile struct beacon_status_timed *)r)->key_started_ms = now_ms;
        ((volatile struct beacon_status_timed *)r)->progress_ms = now_ms;
        ((volatile struct beacon_status_timed *)r)->pending_since_ms = 0;
        ((volatile struct beacon_status_timed *)r)->clear_deadline_ms = 0;
        ((volatile struct beacon_status_timed *)r)->last_tx_ms = 0;
        r->magic = BEACON_STATUS_MAGIC;     /* publish last */
    }
    pass = ++r->passes;
    ((volatile struct beacon_status_timed *)r)->now_ms = now_ms;
    if (!clock_ok || tx_permitted == SERVICE_TX_RESOURCE_FAULT) {
        uint8_t fault = !clock_ok ? BEACON_FAULT_CLOCK : BEACON_FAULT_RX;
        /* Drop, never defer, a command pressed now: a queued ARM must not
         * clear the fault and arm unattended when the clock recovers. */
        if (rd8(0x1c3f8u)) wr8(0x1c3f8u, 0);
        if (r->phase != BEACON_PHASE_FAULT) {
            if (r->phase != BEACON_PHASE_IDLE) run_fault(fault);
            else {
                r->armed = 0; r->phase = BEACON_PHASE_FAULT; r->fault = fault;
                r->flags &= (uint16_t)~(BEACON_PENDING | BEACON_CLEAR | BEACON_READY | BEACON_MANUAL | BEACON_MESSAGE);
                r->reserved = WAIT_NONE;
            }
        }
        return;
    }
    pass = now_ms;
    run_now = pass;
    key_watch(pass);
#ifdef COMPANION
    msg_poll(pass);
#endif
    if (r->phase == BEACON_PHASE_FAULT) fault_retry(pass);
    if (r->phase == BEACON_PHASE_FAULT) return;
    if (!r->armed && !(r->flags & (BEACON_MANUAL | BEACON_MESSAGE))) {
        r->flags &= (uint16_t)~(BEACON_PENDING | BEACON_CLEAR | BEACON_READY | BEACON_MANUAL | BEACON_MESSAGE);
        r->reserved = WAIT_NONE;
    }
    r->interval=beacon_interval(pass);
    smart_schedule(pass);
    if (!r->armed && !(r->flags & (BEACON_MANUAL | BEACON_MESSAGE)) && r->phase == BEACON_PHASE_IDLE) return;

    if (r->phase >= BEACON_PHASE_REQUEST && r->phase <= BEACON_PHASE_STREAM) {
        int voice = voice_ptt();
        if (voice) {
            interrupt_beacon(pass, 1);
            return;
        }
        if (!tx_owner_valid() || aprs_owner != request_owner ||
            (keyed() ? !keyed_on_owner() : band() != request_owner)) {
            interrupt_beacon(pass, 0);
            r->armed = 0;
            r->flags &= (uint16_t)~BEACON_MANUAL;
            r->reserved = WAIT_BAND;
            return;
        }
    }

    switch (r->phase) {
    case BEACON_PHASE_IDLE:
        if (!pending_ready(pass)) return;
        if (tx_permitted != SERVICE_TX_ALLOWED) return;
        /* Fresh snapshot and all gates are checked again after RX acknowledges stop. */
        if (!publish_next()) {
#ifdef COMPANION
            /* A message has no GPS dependency. Failed revalidation is final
             * for this request, otherwise it monopolizes the pending slot. */
            if (r->flags & BEACON_MESSAGE) {
                msg_finish(LINK_BOX_FAILED, LINK_MSG_INVALID);
                r->flags &= (uint16_t)~(BEACON_PENDING | BEACON_CLEAR | BEACON_READY);
                r->reserved = WAIT_NONE;
                return;
            }
#endif
            r->reserved = WAIT_GPS;
            r->flags &= (uint16_t)~(BEACON_CLEAR | BEACON_READY);
            return;
        }
        {
        uint32_t hz = operating_hz();
        if (!tx_channel_valid(hz) || band() != aprs_owner ||
            !idle_ok() || !aprs_settings_tx_ok() || channel_busy()) {
            SLOT->magic = 0;
            r->flags &= (uint16_t)~(BEACON_CLEAR | BEACON_READY);
            return;
        }
        }
        r->flags &= (uint16_t)~(BEACON_PENDING | BEACON_CLEAR | BEACON_READY);
        r->reserved = WAIT_NONE;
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
            if ((!r->armed && !(r->flags & (BEACON_MANUAL | BEACON_MESSAGE))) || !publish_next()) {
                interrupt_beacon(pass, 0);
                return;
            }
            if (!aprs_dynamic_begin_fresh(request_owner)) {
                run_fault(BEACON_FAULT_ARM);
                return;
            }
            r->flags &= (uint16_t)~BEACON_MANUAL;
            r->last_isr = rd32(APRS_STATE_ADDRESS + 4u);
            r->stall = 0;
            r->started = pass;
            ((volatile struct beacon_status_timed *)r)->progress_ms = pass;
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
#ifdef COMPANION
            msg_finish(LINK_BOX_SENT, LINK_MSG_OK);
#endif
            return;
        }
        count = rd32(APRS_STATE_ADDRESS + 4u);
        if (count != r->last_isr) {
            r->last_isr = count; r->stall = 0;
            ((volatile struct beacon_status_timed *)r)->progress_ms = pass;
        }
        else {
            uint32_t stalled = pass - ((volatile struct beacon_status_timed *)r)->progress_ms;
            r->stall = stalled > 0xffffu ? 0xffffu : (uint16_t)stalled;
            if (stalled >= (count == 0u ? 150u : 20u)) run_fault(BEACON_FAULT_STALL);
        }
        return;
    case BEACON_PHASE_RELEASE:
        /* While the mic owns the shared request, leave release to stock. */
        if (voice_ptt()) {
            r->started = pass;
            return;
        }
        request(0);
        if (!(rd8(0x12422u) & 0x80u)
            && !rd8(0x11fddu)
        ) {
            r->phase = BEACON_PHASE_IDLE;
            if (r->flags & BEACON_INTERRUPTED) {
                r->flags &= (uint16_t)~BEACON_INTERRUPTED;
                r->next_slot = pass + 1000u;
            } else {
                r->next_slot = pass + r->interval;
                ((volatile struct beacon_status_timed *)r)->last_tx_ms = pass;
                MOTION->tx_course = smart_moving(pass) ? MOTION->course : APRS_NO_COURSE;
            }
        }
        else if ((uint32_t)(pass - r->started) > RUN_BURST_TIMEOUT) run_fault(BEACON_FAULT_DEADLINE);
        return;
    default:
        r->phase = BEACON_PHASE_IDLE;
    }
}
