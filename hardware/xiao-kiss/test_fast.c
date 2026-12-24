/* Host test: the link module (link0.c) against the XIAO side (link_rx.h,
 * remote_in.h) with simulated SCI4 and an asynchronous DTC. Bytes only arrive
 * when MAIN uses LINK_BRR. The DTC model moves at most DTC_PER_PASS bytes per
 * pass (153,600 baud is ~17 bytes per ~0.9 ms pass), keeps TEND clear while it
 * is moving, and can lose an activation, start late, or stop mid-frame. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define MODULE_HOST_TEST
#include "../../target/modules/aprsrx/afsk.h"
static uint8_t registers[0x90000] __attribute__((aligned(16)));
static uint32_t words[0x90000 / 4];
static struct afsk_frame fake_slots[AFSK_SLOTS];
#include "main/link_rx.h"
#include "main/remote_in.h"

static struct parser parser;
static struct link_rx rx;
static struct rin xin;
static unsigned polls, dropped, info_requests, old_xiao;
static uint32_t now_ms;
static uint8_t burst_got[1280];
static unsigned burst_pieces, burst_side, burst_start, burst_signal;
#define BRR_REG registers[0x88261]
/* Wire capture while tracking: what MAIN meant to send vs what left TDR. */
static uint8_t expect[1 << 16], actual[1 << 16];
static unsigned n_expect, n_actual, tracking;
void host_tx(uint8_t b) {
    if (tracking) { assert(n_actual < sizeof actual); actual[n_actual++] = b; }
    if (BRR_REG != LINK_BRR) { dropped++; return; } /* framing garbage at the XIAO */
    unsigned len = feed(&parser, b);
    if (!len) return;
    const uint8_t *ax;
    unsigned n;
    switch (link_rx_body(&rx, parser.data, len, &ax, &n)) {
    case LINK_EV_POLL: polls++; break;
    case LINK_EV_INFO_REQUEST: polls++; info_requests++; break;
    case LINK_EV_INPUT_RESULT: rin_result(&xin, rx.in_id, rx.in_result); break;
    case LINK_EV_BURST:
        assert(n == 8 + 256 && ax[2] < 5);
        burst_pieces |= 1u << ax[2]; burst_side = ax[3];
        burst_start = (unsigned)ax[4] << 8 | ax[5]; burst_signal = (unsigned)ax[6] << 8 | ax[7];
        memcpy(burst_got + 256u * ax[2], ax + 8, 256);
        break;
    }
}
/* DTC model state, read by host_tdr below. */
enum { DTC_PER_PASS = 17 };
static unsigned dtc_bytes, dtc_armed, lose_next, delay_next, delay, stop_after_next, stop_after, stop_at_one_next, stop_at_one;
static int cra_left(void);
static int host_kick_irq_ok(void);
void host_tdr(uint8_t b) { /* a CPU write to TDR4: never while the DTC owns the frame */
    assert(!(dtc_armed && cra_left()));
    assert(host_kick_irq_ok()); /* with the DTC, byte 0 + TIE happen with interrupts masked */
    host_tx(b);
}
#include "../../target/modules/link0/link0.c"
static int cra_left(void) { return txrec.cra != 0; }
static int host_kick_irq_ok(void) {
    /* DTC: TIE, IR 0 and IEN0 before byte 0, masked */
    return !dtc.on || (host_irq_off && (registers[0x88262] & 0x80) && !registers[0x870e8] && (registers[0x8721d] & 1));
}

#define EVT (&registers[0x12046])
#define DTCST_ registers[0x8740c]
#define DTCVBR_ words[0x87404 / 4]
#define MSTPA_ words[0x80010 / 4]
#define ROUTED() (registers[0x871e8] == 1 && (registers[0x8721d] & 1) && (SCR & 0x80) && (DTCST_ & 1))
static void host_dtc_kick(void) { /* end of dtc_kick: routing must be ours, record complete */
    assert(ROUTED() && DTCVBR_ == 0x1d000u);
    assert(txrec.mra == 0x08 && txrec.mrb == 0 && txrec.dar == 0x88263u && txrec.cra >= 1 && txrec.sar == 0x1e449u);
    if (tracking) { /* the frame as encoded: first byte already left via TDR */
        unsigned n = txrec.cra + 1u;
        memcpy(expect + n_expect, &registers[0x1e448], n);
        n_expect += n;
    }
    dtc_armed = !lose_next;
    if (lose_next) lose_next--;
    delay = delay_next; delay_next = 0;
    if (txrec.cra > stop_after_next) { stop_after = stop_after_next; stop_after_next = 0; } /* else wait for a longer frame */
    stop_at_one = stop_at_one_next; stop_at_one_next = 0;
    SSR = 0x00; /* byte 0 shifting: TEND clear */
    if (!dtc_armed) SSR = 0x84; /* lost: the transmitter goes idle with bytes left */
}
static void dtc_step(void) { /* one pass of hardware time */
    if (!dtc_armed) return;
    if (!ROUTED()) { dtc_armed = 0; return; } /* routing removed: no further TXI */
    if (delay) { delay--; SSR = 0x84; return; } /* activation late: looks idle meanwhile */
    for (unsigned i = 0; i < DTC_PER_PASS && txrec.cra; i++) {
        if (stop_after && !--stop_after) { dtc_armed = 0; SSR = 0x84; return; }
        if (stop_at_one && txrec.cra == 1) { dtc_armed = 0; SSR = 0x84; return; }
        host_tx(registers[txrec.sar]);
        dtc_bytes++;
        txrec.sar++;
        txrec.cra--;
    }
    if (!txrec.cra) { dtc_armed = 0; registers[0x870e8] = 1; SSR = 0x84; } /* count end: IR to the CPU (IPR 0) */
    else SSR = 0x00;
}
static void ticks(unsigned n) {
    while (n--) {
        tick();
        dtc_step();
        now_ms = k.passes * 1000u / 1130u;
    }
}
static void inject(const uint8_t *w, unsigned n) { /* paced like bridge.c */
    ticks(35);
    for (unsigned j = 0; j < n; j++) {
        if (BRR_REG == LINK_BRR) {
            uint8_t s = SSR;
            R(0x88265) = w[j]; SSR = (uint8_t)(s | 0x40); tick(); SSR = (uint8_t)(SSR & ~0x40);
            dtc_step();
        }
        ticks(3);
    }
}
/* Answer the next poll as bridge.c does. 0 none, 1 reply, 2 input, 4 ignored, 5 identity. */
static int answer(void) {
    unsigned p = polls, q = info_requests;
    for (unsigned i = 0; i < 4 * STATS_TICKS && polls == p; i++) ticks(1);
    if (polls == p) return 0;
    uint8_t w[MAX_WIRE];
    if (info_requests != q) { /* rx7 asks who we are; an older XIAO ignores it */
        static const uint8_t ip[4] = {10, 0, 0, 7};
        if (old_xiao) return 4;
        inject(w, link_info_reply(w, &rx, ip, "abc1234"));
        return 5;
    }
    if (rin_offerable(&xin, now_ms)) { inject(w, rin_offer(w, rx.challenge, &xin, now_ms)); return 2; }
    inject(w, link_reply(w, &rx, 1));
    return 1;
}
static int mirror_matches(void) { return !memcmp(rx.published, &registers[0xc94], LINK_BLOCK); }
static void wait_dtc(void) { /* after a failure MAIN tries the DTC again by itself */
    for (int i = 0; i < 1000 && !dtc.on; i++) assert(answer() == 1);
    assert(dtc.on && k.passes - dtc.fail_at >= DTC_RETRY);
}
static void quiesced(void) { /* TXI4 and the DTC as stock leaves them */
    assert(!dtc.on && BRR_REG == LINK_BRR && !(DTCST_ & 1) && (MSTPA_ & 0x08000000u));
    assert(!registers[0x871e8] && !(registers[0x8721d] & 1) && !(SCR & 0x80));
    assert(!registers[0x871e7] && !(registers[0x8721c] & 0x80) && !(SCR & 0x40));
}
/* Arm a fault for the next DTC frame, change the screen so one is sent, and
 * expect a stall snapshot and the CPU taking over. Returns the stalled frame's length. */
static unsigned expect_stall(void) {
    unsigned st = dtc.stalls;
    registers[0xc94 + 0x300] ^= 0x0f;
    for (unsigned i = 0; i < 4000 && dtc.stalls == st; i++) ticks(1);
    assert(dtc.stalls == st + 1);
    assert(stall.n >= 2 && stall.iselr == 1 && (stall.ier1d & 1) && (stall.scr & 0x80) && (stall.dtcst & 1));
    assert(stall.sar >= 0x1e449u && stall.sar + stall.cra == 0x1e448u + stall.n);
    quiesced();
    return stall.n;
}

int main(void) {
    words[0x80014 / 4] = 0xffff7f09;      /* SCI4 in module stop */
    MSTPA_ = 0x08000000u;                  /* DTC in module stop, as stock leaves it */
    registers[0x88264] = 0x84;
    for (unsigned i = 0; i < LINK_BLOCK; i++) registers[0xc94 + i] = (uint8_t)(i * 7 + 3);

    /* A panel power-off mid-session left the port, TXI4 and the DTC enabled
     * with the clock stopped. The link starts anyway. */
    registers[0x8c060] = 0x20; SCR = 0x70;
    registers[0x8721d] = 1; registers[0x871e8] = 1; DTCST_ = 1; DTCVBR_ = 0x1d000u;
    assert(sci_on() && !DTCST_ && !registers[0x871e8] && !(registers[0x8721d] & 1) && SCR != 0x70);
    sci_off();

    /* Someone else owns the DTC: the CPU carries the whole screen instead, at
     * the same rate, and the other owner's setup is untouched. */
    DTCST_ = 1; DTCVBR_ = 0x1c000u;
    remote_grant = 1800u * 1130u;
    for (int i = 0; i < 60; i++) assert(answer() == 1);
    assert(!dtc.on && dtc.refused && BRR_REG == LINK_BRR && DTCVBR_ == 0x1c000u && (DTCST_ & 1));
    assert(!dtc.kicks && !dropped && mirror_matches() && rx.complete);
    DTCST_ = 0; DTCVBR_ = 0;

    /* Once it is free MAIN takes it, and the screen still converges. */
    wait_dtc();
    assert((DTCST_ & 1) && DTCVBR_ == 0x1d000u && !(MSTPA_ & 0x08000000u));
    for (int i = 0; i < 40; i++) assert(answer() == 1);
    assert(dtc.kicks > 23 && !dtc.stalls && mirror_matches() && rx.complete);
    assert(!registers[0x871e8] && !(registers[0x8721d] & 1)); /* routing off between frames */

    /* Exact wire bytes: everything MAIN encoded left TDR once, in order. */
    n_expect = n_actual = 0; tracking = 1;
    for (int i = 0; i < 8; i++) { registers[0xc94 + 40 * i] ^= 0x5a; assert(answer() == 1); }
    while (k.n) ticks(1);
    tracking = 0;
    assert(n_expect > 200 && n_actual == n_expect && !memcmp(expect, actual, n_expect) && mirror_matches());

    /* A late activation (idle for fewer than STALL_IDLE passes) is not a stall. */
    delay_next = STALL_IDLE - 1;
    registers[0xc94 + 0x10] ^= 0x01;
    for (int i = 0; i < 3; i++) assert(answer() == 1);
    assert(dtc.on && !dtc.stalls && mirror_matches());

    /* Remote input still lands (the XIAO still paces bytes). */
    uint16_t id = rin_tap(&xin, 25, 118, now_ms);
    assert(rin_decoded(&xin, id, 0x03, 0x12, now_ms));
    assert(answer() == 2); ticks(5);
    assert(EVT[0] == 0x03 && EVT[1] == 0x12);
    ticks(600);
    assert(EVT[0] == 0 && xin.last_result == LINK_IN_APPLIED);

    /* A ship burst arrives in five pieces, byte for byte, and is then released. */
    volatile struct ais_tap *tap = (volatile struct ais_tap *)&registers[AIS_TAP_ADDR];
    for (unsigned i = 0; i < AIS_TAP_N; i++) registers[0x1eb00 + i] = (uint8_t)(i * 5 + i / 256);
    tap->addr = 0x1eb00; tap->id = 7; tap->start = 0x123; tap->side = 1; tap->signal = 0x1f4; tap->ready = 1;
    for (int i = 0; i < 6 && tap->ready; i++) assert(answer() == 1);
    ticks(100);
    assert(!tap->ready && burst_pieces == 31 && burst_side == 1 && burst_start == 0x123 && burst_signal == 0x1f4);
    assert(!memcmp(burst_got, &registers[0x1eb00], AIS_TAP_N));
    tap->addr = 0x1000; tap->ready = 1; burst_pieces = 0;  /* an address outside the receiver's memory sends nothing */
    ticks(50); assert(!burst_pieces); tap->ready = 0;

    /* Lost activation: abandoned with a snapshot, never edited; the CPU takes over. */
    lose_next = 1;
    expect_stall();
    assert(stall.sar == 0x1e449u && stall.cra == stall.n - 1u);
    for (int i = 0; i < 20; i++) assert(answer() == 1);
    assert(!dtc.on && mirror_matches());

    /* Mid-frame stall: the snapshot shows how far the DTC got. */
    wait_dtc();
    for (int i = 0; i < 3; i++) assert(answer() == 1);
    stop_after_next = 10;
    expect_stall();
    assert(stall.sar == 0x1e449u + 9 && stall.cra == stall.n - 10u);
    for (int i = 0; i < 20; i++) assert(answer() == 1);
    assert(mirror_matches());

    /* One byte left: after the abort no TXI can move it. */
    wait_dtc();
    for (int i = 0; i < 3; i++) assert(answer() == 1);
    stop_at_one_next = 1;
    n_expect = n_actual = 0; tracking = 1;
    unsigned n = expect_stall();
    unsigned moved = dtc_bytes;
    tracking = 0;
    /* Everything before the stalled frame, and its first n-1 bytes, left in order. */
    assert(n == stall.n && stall.cra == 1 && n_actual == n_expect - 1 && !memcmp(actual, expect, n_actual));
    ticks(2000);
    assert(dtc_bytes == moved && !dtc_armed);   /* no TXI moved the last byte after the abort */
    for (int i = 0; i < 20; i++) assert(answer() == 1);
    assert(mirror_matches());

    /* The XIAO restarts with an empty screen: the refresh fills it again
     * without MAIN noticing or changing anything. */
    wait_dtc();
    memset(&rx, 0, sizeof rx); parser.active = 0;
    unsigned st = dtc.stalls;
    for (int i = 0; i < 80 && !rx.complete; i++) assert(answer() == 1);
    assert(rx.complete && mirror_matches() && dtc.on && dtc.stalls == st);
    for (int i = 0; i < 3; i++) assert(answer() == 1);

    /* MAIN goes quiet: SCI4 and the DTC are released. */
    /* Stats bit1 shows the grant; its end sends one last stats frame with
     * bit1 clear before the link falls silent. */
    for (unsigned i = 0; i < 3 * STATS_TICKS && !(rx.stats.flags & 2); i++) ticks(1);
    assert(rx.stats.flags & 2);
    unsigned seen = rx.stats_seen;
    rin.on = 1; rin.until = k.passes + 10;
    for (unsigned i = 0; i < 400 && rx.stats_seen == seen; i++) ticks(1);
    assert(rx.stats_seen == seen + 1 && !(rx.stats.flags & 2) && !rin.stats_due);
    ticks(IDLE_OFF + 4 * STATS_TICKS);
    assert(rx.stats_seen == seen + 1);
    assert(!k.on);
    assert(!dtc.on && !(DTCST_ & 1) && (MSTPA_ & 0x08000000u));
    assert(!registers[0x871e8] && !(registers[0x8721d] & 1) && !(SCR & 0x80));

    /* rx7 companion block (MENU > Modchip). Quiet, nothing granted. */
    volatile struct link_companion *c = COMP;
    assert(c->magic == LINK_COMP_MAGIC && c->link == LINK_COMP_IDLE && !c->grant_left && !c->info);
    assert(c->passes == k.passes);
    /* The page opens: it keeps setting watch, the link wakes and polls, and
     * the first poll it can spare asks who the XIAO is. */
    unsigned asked = info_requests, r = 0;
    for (int i = 0; i < 200 && r != 5; i++) { c->watch = 1; r = answer(); }
    assert(r == 5 && info_requests == asked + 1);
    ticks(5);
    assert(c->info && c->ip[0] == 10 && c->ip[3] == 7 && !memcmp((const void *)c->xver, "abc1234", 8));
    assert(c->peer_age < 400 && c->link != LINK_COMP_IDLE && !rin.on);
    /* While watched it keeps polling; no second request inside INFO_EVERY. */
    /* SCI4 never idles off between page polls. */
    for (int i = 0; i < 5; i++) { c->watch = 1; r = answer(); assert(r == 1); }
    assert(info_requests == asked + 1 && dtc.on && c->link == LINK_COMP_ACTIVE);
    /* A grant from the front panel takes the remote-auth path. */
    c->request = 60u * LINK_COMP_PASSES_PER_S;
    ticks(2);
    assert(!c->request && rin.on && c->grant_left > 59u * LINK_COMP_PASSES_PER_S);
    for (unsigned i = 0; i < 3 * STATS_TICKS && !(rx.stats.flags & 2); i++) { c->watch = 1; ticks(1); }
    assert(rx.stats.flags & 2);
    /* Revoke: the grant expires through input_tick, which tells the XIAO. */
    seen = rx.stats_seen;
    c->request = LINK_COMP_REVOKE;
    for (unsigned i = 0; i < 400 && rx.stats_seen == seen; i++) ticks(1);
    assert(!rin.on && !c->grant_left && !c->request && !(rx.stats.flags & 2));
    /* Out of range: ignored. A request left by an earlier module: dropped at start. */
    c->request = COMP_GRANT_MAX + 1u;
    ticks(2);
    assert(!rin.on && !c->request);
    comp.started = 0;
    c->request = 1000;
    ticks(2);
    assert(!rin.on && !c->request && !c->info);
    /* An older XIAO never answers the identity request: it stays unknown, the
     * link keeps working, and it is not asked again for INFO_EVERY. */
    old_xiao = 1; comp.info_at = 0;
    asked = info_requests; r = 0;
    for (int i = 0; i < 200 && r != 4; i++) { c->watch = 1; r = answer(); }
    assert(r == 4 && !c->info);
    for (int i = 0; i < 5; i++) { c->watch = 1; r = answer(); assert(r == 1); }
    assert(info_requests == asked + 1 && !c->info && dtc.on);
    /* The page closes: watch stops, the link goes quiet again. */
    ticks(WATCH_HOLD + IDLE_OFF + 4 * STATS_TICKS);
    assert(!comp.watched && !k.on && c->link == LINK_COMP_IDLE);

    printf("rx7 companion passed: identity, grant, revoke, stale and oversize requests, older XIAO\n");
    printf("link4 passed: %u stalls, %u DTC frames, CPU takeover, exact wire bytes, %u dropped, %u bad\n",
           (unsigned)dtc.stalls, (unsigned)dtc.kicks, dropped, (unsigned)rx.bad);
    return 0;
}
