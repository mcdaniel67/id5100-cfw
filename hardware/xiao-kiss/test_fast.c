/* Host test: link4 (link0.c -DLINK_DUPLEX -DLINK_MSG -DLINK_INPUT -DLINK_FAST)
 * against the XIAO side (link_rx.h, remote_in.h, link_speed.h) with simulated
 * SCI4 and an asynchronous DTC. Bytes only arrive when both sides use the same
 * BRR. The DTC model moves at most DTC_PER_PASS bytes per pass (153,600 baud is
 * ~17 bytes per ~0.9 ms pass), keeps TEND clear while it is moving, and can lose
 * an activation, start late, or stop mid-frame.
 *   cc -std=c11 -fsanitize=address,undefined -DLINK_DUPLEX -DLINK_MSG -DLINK_INPUT -DLINK_FAST -DPARSER_MAX=128 test_fast.c */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define MODULE_HOST_TEST
#include "../../target/modules/aprsrx/afsk.h"
#ifdef LINK_APPS
void host_display(unsigned offset, const uint8_t *data, unsigned len) {
    (void)offset; (void)data; (void)len;
    assert(0 && "no display without local launch");
}
#endif
static uint8_t registers[0x90000] __attribute__((aligned(16)));
static uint32_t words[0x90000 / 4];
static struct afsk_frame fake_slots[AFSK_SLOTS];
#include "main/link_rx.h"
#include "main/remote_in.h"
#include "main/link_speed.h"

static struct parser parser;
static struct link_rx rx;
static struct rin xin;
static struct lspeed ls;
static unsigned polls, offers, dropped, info_requests, old_xiao;
static uint32_t now_ms;
#define BRR_REG registers[0x88261]
/* Wire capture while tracking: what MAIN meant to send vs what left TDR. */
static uint8_t expect[1 << 16], actual[1 << 16];
static unsigned n_expect, n_actual, tracking;
void host_tx(uint8_t b) {
    if (tracking) { assert(n_actual < sizeof actual); actual[n_actual++] = b; }
    if (BRR_REG != ls.brr) { dropped++; return; } /* framing garbage at the XIAO */
    unsigned len = feed(&parser, b);
    if (!len) return;
    lspeed_valid(&ls, now_ms);
    const uint8_t *ax;
    unsigned n;
    switch (link_rx_body(&rx, parser.data, len, &ax, &n)) {
    case LINK_EV_POLL: polls++; break;
    case LINK_EV_INFO_REQUEST: polls++; info_requests++; break;
    case LINK_EV_CAPS_OFFER: offers++; break;
    case LINK_EV_INPUT_RESULT: rin_result(&xin, rx.in_id, rx.in_result); break;
    }
}
/* DTC model state, read by host_tdr below. */
enum { DTC_PER_PASS = 17 };
static unsigned dtc_bytes, dtc_armed, lose_next, delay_next, delay, stop_after_next, stop_after, stop_at_one_next, stop_at_one;
static int cra_left(void);
static int host_kick_irq_ok(void);
void host_tdr(uint8_t b) { /* a CPU write to TDR4: never while the DTC owns the frame */
    assert(!(dtc_armed && cra_left()));
    assert(host_kick_irq_ok()); /* in fast mode, byte 0 + TIE happen with interrupts masked */
    host_tx(b);
}
#include "../../target/modules/link0/link0.c"
static int cra_left(void) { return txrec.cra != 0; }
static int host_kick_irq_ok(void) {
    /* fast: TIE, IR 0 and IEN0 before byte 0, masked */
    return !fast.on || (host_irq_off && (registers[0x88262] & 0x80) && !registers[0x870e8] && (registers[0x8721d] & 1));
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
    stop_after = stop_after_next; stop_after_next = 0;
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
        if (lspeed_expired(&ls, now_ms)) parser.active = 0;
    }
}
#ifdef LINK_APPS
/* RXI4 in DTC repeat mode: only while routed, with the record as programmed. */
static void ring_byte(uint8_t b) {
    assert((SCR & 0x50) == 0x50 && registers[0x871e7] == 1 && (registers[0x8721c] & 0x80) && (DTCST_ & 1));
    assert(rxrec.mra == 0x40 && rxrec.mrb == 0x08 && rxrec.sar == 0x88265u && (rxrec.cra >> 8) == RING_SIZE);
    assert(rxrec.dar >= RING_ADDR && rxrec.dar < RING_ADDR + RING_SIZE);
    registers[rxrec.dar] = b;
    if ((rxrec.cra & 255) == 1) { rxrec.cra = RING_SIZE << 8 | RING_SIZE; rxrec.dar = RING_ADDR; }
    else { rxrec.cra--; rxrec.dar++; }
}
#endif
static void inject(const uint8_t *w, unsigned n) { /* paced like bridge.c */
    ticks(35);
    for (unsigned j = 0; j < n; j++) {
        if (BRR_REG == ls.brr) {
#ifdef LINK_APPS
            if (fast.on) { ring_byte(w[j]); ticks(4); continue; }
#endif
            uint8_t s = SSR;
            R(0x88265) = w[j]; SSR = (uint8_t)(s | 0x40); tick(); SSR = (uint8_t)(SSR & ~0x40);
            dtc_step();
        }
        ticks(3);
    }
}
/* Answer the next poll or offer as bridge.c does. 0 none, 1 reply, 2 input, 3 accept. */
static int answer(void) {
    unsigned p = polls, o = offers, q = info_requests;
    for (unsigned i = 0; i < 4 * STATS_TICKS && polls == p && offers == o; i++) ticks(1);
    if (polls == p && offers == o) return 0;
    uint8_t w[MAX_WIRE];
    if (offers != o) {
        if (!lspeed_offer_ok(&ls, rx.caps_brr)) return 0;
        inject(w, link_caps_accept(w, &rx));
        lspeed_switch(&ls, now_ms);
        return 3;
    }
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
static void step_up(unsigned want_offers) {
    int r = 0;
    for (int i = 0; i < 1000 && r != 3; i++) r = answer();
    assert(r == 3 && offers == want_offers);
    for (unsigned i = 0; i < 300 && !fast.on; i++) ticks(1); /* after the 9600 frame in flight */
    assert(fast.on && BRR_REG == LINK_BRR_FAST && ls.brr == LINK_BRR_FAST);
}
static void quiesced(void) { /* TXI4 and the DTC as stock leaves them */
    assert(!fast.on && BRR_REG == LINK_BRR_SLOW && !(DTCST_ & 1) && (MSTPA_ & 0x08000000u));
    assert(!registers[0x871e8] && !(registers[0x8721d] & 1) && !(SCR & 0x80));
    assert(!registers[0x871e7] && !(registers[0x8721c] & 0x80) && !(SCR & 0x40));
}
/* Arm a fault for the next DTC frame, change the screen so one is sent, and
 * expect a stall snapshot and a fallback. Returns the stalled frame's length. */
static unsigned expect_stall(void) {
    unsigned st = fast.stalls, fb = fast.fallbacks;
    registers[0xc94 + 0x300] ^= 0x0f;
    for (unsigned i = 0; i < 4000 && fast.stalls == st; i++) ticks(1);
    assert(fast.stalls == st + 1 && fast.fallbacks == fb + 1);
    assert(stall.n >= 2 && stall.iselr == 1 && (stall.ier1d & 1) && (stall.scr & 0x80) && (stall.dtcst & 1));
    assert(stall.sar >= 0x1e449u && stall.sar + stall.cra == 0x1e448u + stall.n);
    quiesced();
    return stall.n;
}

int main(void) {
#ifdef LINK_APPS
    app_page(NULL, NULL);
#endif
    words[0x80014 / 4] = 0xffff7f09;      /* SCI4 in module stop */
    MSTPA_ = 0x08000000u;                  /* DTC in module stop, as stock leaves it */
    registers[0x88264] = 0x84;
    lspeed_init(&ls);
    for (unsigned i = 0; i < LINK_BLOCK; i++) registers[0xc94 + i] = (uint8_t)(i * 7 + 3);

    /* Someone else owns the DTC: link4 never offers 153,600. */
    DTCST_ = 1; DTCVBR_ = 0x1c000u;
    remote_grant = 1800u * 1130u;
    for (int i = 0; i < 6; i++) assert(answer() == 1);
    assert(!offers && !fast.on && BRR_REG == LINK_BRR_SLOW && DTCVBR_ == 0x1c000u);
    DTCST_ = 0; DTCVBR_ = 0;

    /* Step-up, then the whole screen converges through the DTC. */
    step_up(1);
    assert((DTCST_ & 1) && DTCVBR_ == 0x1d000u && !(MSTPA_ & 0x08000000u));
    for (int i = 0; i < 40; i++) assert(answer() == 1);
    assert(fast.kicks > 23 && !fast.stalls && mirror_matches() && rx.complete);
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
    assert(fast.on && !fast.stalls && mirror_matches());

    /* Remote input still lands at 153,600 (the XIAO still paces bytes). */
    uint16_t id = rin_tap(&xin, 25, 118, now_ms);
    assert(rin_decoded(&xin, id, 0x03, 0x12, now_ms));
    assert(answer() == 2); ticks(5);
    assert(EVT[0] == 0x03 && EVT[1] == 0x12);
    ticks(600);
    assert(EVT[0] == 0 && xin.last_result == LINK_IN_APPLIED);

    /* Lost activation: abandoned with a snapshot, never edited; back to 9600. */
    lose_next = 1;
    expect_stall();
    assert(stall.sar == 0x1e449u && stall.cra == stall.n - 1u);
    for (int i = 0; i < 20; i++) assert(answer() == 1);   /* working at 9600, no re-offer yet */
    assert(offers == 1 && mirror_matches());

    /* Mid-frame stall: the snapshot shows how far the DTC got. */
    step_up(2);
    for (int i = 0; i < 3; i++) assert(answer() == 1);
    stop_after_next = 10;
    expect_stall();
    assert(stall.sar == 0x1e449u + 9 && stall.cra == stall.n - 10u);
    for (int i = 0; i < 20; i++) assert(answer() == 1);
    assert(mirror_matches());

    /* One byte left: after the abort no TXI can move it. */
    step_up(3);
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

    /* XIAO reboots at 9600 while fast: MAIN falls back on its own. */
    step_up(4);
    lspeed_init(&ls); parser.active = 0;
    unsigned fb = fast.fallbacks, st = fast.stalls;
    for (unsigned i = 0; i < FAST_TIMEOUT + 2 * STATS_TICKS && fast.on; i++) ticks(1);
    assert(fast.fallbacks == fb + 1 && fast.stalls == st);
    while (k.n) ticks(1);
    quiesced();

    /* MAIN goes quiet: the DTC is released and the XIAO drops back by itself. */
    step_up(5);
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
    assert(!fast.on && !(DTCST_ & 1) && (MSTPA_ & 0x08000000u));
    assert(!registers[0x871e8] && !(registers[0x8721d] & 1) && !(SCR & 0x80));
    assert(ls.brr == LINK_BRR_SLOW);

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
    /* It steps up once, then stays: SCI4 never idles off between page polls. */
    for (int i = 0; i < 20 && !fast.on; i++) { c->watch = 1; (void)answer(); }
    for (unsigned i = 0; i < 300 && !fast.on; i++) ticks(1);
    unsigned sw = fast.switches;
    for (int i = 0; i < 5; i++) { c->watch = 1; r = answer(); assert(r == 1); }
    assert(info_requests == asked + 1 && fast.switches == sw && fast.on && c->link == LINK_COMP_FAST);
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
    for (int i = 0; i < 5; i++) { c->watch = 1; r = answer(); assert(r == 1 || r == 3); }
    assert(info_requests == asked + 1 && !c->info && fast.on);
    /* The page closes: watch stops, the link goes quiet again. */
    ticks(WATCH_HOLD + IDLE_OFF + 4 * STATS_TICKS);
    assert(!comp.watched && !k.on && c->link == LINK_COMP_IDLE);

    printf("rx7 companion passed: identity, grant, revoke, stale and oversize requests, older XIAO\n");
    printf("link4 passed: %u switches, %u fallbacks, %u stalls, %u DTC frames, exact wire bytes, %u bad\n",
           (unsigned)fast.switches, (unsigned)fast.fallbacks, (unsigned)fast.stalls, (unsigned)fast.kicks,
           (unsigned)rx.bad);
    return 0;
}
