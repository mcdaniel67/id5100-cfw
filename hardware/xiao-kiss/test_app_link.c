/* Exercise both real parsers, the RAM tick, the companion renderer and the
 * stock-first sender. Optional trace for the head firmware simulation. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define MODULE_HOST_TEST
#define LINK_DUPLEX
#define LINK_APPS
#include "../../target/modules/aprsrx/afsk.h"
static uint8_t registers[0x90000];
static uint32_t words[0x90000 / 4];
static struct afsk_frame fake_slots[AFSK_SLOTS];
#include "../../target/modules/link0/link0.c"
#ifdef LINK_FAST
#include "main/link_rx.h"
#include "main/link_speed.h"
/* XIAO side of the step-up. `modern` off is firmware without burst support. */
static struct lspeed speed;
static struct link_rx peer_rx;
static unsigned modern, switching, offers_seen, most, lose_accept, gap_at, app_polls;
#endif

static struct parser rx;
static struct app_feed feed_data = {.baud = 9600, .total = 26};
static uint8_t wire[APP_WIRE], screen[APP_BYTES];
static unsigned n, at, ax, drop, commits, shown;
static FILE *trace;

void host_tx(uint8_t byte) {
#ifdef LINK_FAST
    if (BRR != speed.brr) /* framing garbage at the other rate */
        return;
#endif
    unsigned len = feed(&rx, byte);
    if (!len)
        return;
#ifdef LINK_FAST
    lspeed_valid(&speed, k.passes * 1000u / 1130u);
    if (rx.data[0] == LINK_T_CAPS) {
        const uint8_t *body;
        unsigned count;
        assert(link_rx_body(&peer_rx, rx.data, len, &body, &count) == LINK_EV_CAPS_OFFER);
        offers_seen++;
        assert(peer_rx.caps_brr == LINK_CAPS_BURST && at == n);
        if (modern && lspeed_offer_ok(&speed, peer_rx.caps_brr)) {
            at = 0;
            n = lose_accept ? 0 : link_caps_accept(wire, &peer_rx);
            switching = 1;
        }
        return;
    }
    if (rx.data[0] != APP_LINK && rx.data[0] != LINK_T_AX25) { /* the Modchip page's own polls */
        const uint8_t *body;
        unsigned count;
        int ev = link_rx_body(&peer_rx, rx.data, len, &body, &count);
        if (ev == LINK_EV_POLL) {
            at = 0;
            n = link_reply(wire, &peer_rx, 0);
        }
        return;
    }
    app_polls += rx.data[0] == APP_LINK;
    assert(rx.data[0] != APP_LINK || lspeed_apps(&speed));
#endif
    if (rx.data[0] == LINK_T_AX25) {
        assert(len == 41 && !memcmp(rx.data + 1, fake_slots[0].data, 40));
        ax++;
        return;
    }
    assert(rx.data[0] == APP_LINK && at == n);
    if (drop)
        return;
    at = 0;
    n = app_reply(wire, rx.data, len, &feed_data);
    assert(n && n <= sizeof wire);
}

void host_display(unsigned offset, const uint8_t *b, unsigned len) {
    assert(APP_MARK == FBZ_MARK && !(APP_DIRTY & 1) && !(R(0x1207a) & 0xf3));
    unsigned pos = offset - FBZ_LINK;
    if (trace) {
        fputc(offset >> 8, trace);
        fputc(offset, trace);
        fputc(len, trace);
        assert(fwrite(b, 1, len, trace) == len);
    }
    for (unsigned i = 0; i < len;) {
        unsigned t = b[i++];
        if (t < 128)
            pos += t + 1;
        else if (t < 192) {
            memcpy(screen + pos, b + i, t - 127);
            pos += t - 127;
            i += t - 127;
        } else {
            memset(screen + pos, b[i++], t - 191);
            pos += t - 191;
        }
    }
    if (pos == APP_BYTES)
        commits++;
}

#ifdef LINK_FAST
void host_tdr(uint8_t b) { host_tx(b); }
static void host_dtc_kick(void) { assert(fast.on && txrec.cra); }
/* One pass of hardware: 17 bytes each way at 153,600. `gap_at` holds the main
 * loop for ten passes' worth of bytes, the longest gap seen on the radio. */
static void burst(void) {
    for (unsigned i = 0; i < 17 && txrec.cra; i++, txrec.cra--)
        host_tx(registers[txrec.sar++]);
    if (switching || speed.brr != LINK_BRR_FAST || k.passes % 3)
        return;
    unsigned count = gap_at ? 153 : 17;
    unsigned due = n - at < count ? n - at : count;
    if (due > most) most = due;
    for (; count && at < n; count--) {
        assert(registers[0x871e7] == 1 && (registers[0x8721c] & 0x80) && (SCR & 0x50) == 0x50);
        registers[rxrec.dar] = wire[at++];
        if ((rxrec.cra & 255) == 1) {
            rxrec.cra = RING_SIZE << 8 | RING_SIZE;
            rxrec.dar = RING_ADDR;
        } else {
            rxrec.cra--;
            rxrec.dar++;
        }
    }
}
#endif

static void step(void) {
#ifdef LINK_FAST
    if (switching && at == n) { /* the last byte has left: change rate a little later */
        if (++switching == 8) {
            switching = 0;
            lspeed_switch(&speed, k.passes * 1000u / 1130u);
        }
    }
    if (lspeed_expired(&speed, k.passes * 1000u / 1130u))
        rx.active = 0;
    if (fast.on) {
        burst();
        SSR = txrec.cra ? 0 : 0x84;
        tick();
        return;
    }
#endif
    SSR = 0x84;
    if (at < n && k.passes % 4 == 0) {
        R(0x88265) = wire[at++];
        SSR |= 64;
    }
    tick();
}
static void setup(void) {
    memset(&app_panel, 0, sizeof app_panel);
    memset(&k, 0, sizeof k);
    memset(&peer, 0, sizeof peer);
    memset(&input, 0, sizeof input);
    memset(&rx, 0, sizeof rx);
    memset(registers, 0, sizeof registers);
    memset(words, 0, sizeof words);
    memset(screen, 0xa5, sizeof screen);
    n = at = drop = commits = shown = 0;
#ifdef LINK_FAST
    memset(&fast, 0, sizeof fast);
    memset(&ring, 0, sizeof ring);
    memset((void *)&txrec, 0, sizeof txrec);
    lspeed_init(&speed);
    switching = offers_seen = lose_accept = gap_at = app_polls = 0;
#endif
    MSTP = STOP;
    L(0x1b700) = 0x41525831;
    R(0x1b705) = 1;
    L(0x1b724) = 0x1eb7c;
    L(APRS_UI_ADDR) = APRS_UI_MAGIC;
    L(BEACON_STATUS_ADDR) = BEACON_STATUS_MAGIC;
    R(BEACON_STATUS_ADDR + 53) = BEACON_STATUS_TIMED_REV;
    memcpy(registers + 0x12038, "130000", 6);
    R(0x13984) = 0x56;
    R(0xce9) = 0x1d;
}
static void expect(struct app_state s) {
    unsigned goal = ++shown; /* a fast update may land during the key press */
    for (unsigned i = 0; i < 18000 && commits < goal; i++) {
        step();
        APP_DIRTY = 0;
    }
    uint8_t expected[APP_BYTES];
    app_frame(expected, &s, &feed_data, TICK, 0, 0);
    assert(commits == goal && !memcmp(screen, expected, sizeof screen));
    if (trace) {
        fputc(0, trace);
        fputc(0, trace);
        fputc(0, trace);
        assert(fwrite(screen, 1, sizeof screen, trace) == sizeof screen);
    }
}
static void press(unsigned code) {
    R(0x12046) = 0x1d;
    R(0x12047) = code;
    for (unsigned i = 0; i < 8; i++)
        step();
    assert(R(0x12047) == code);
    R(0x12046) = R(0x12047) = 0;
    step();
}
static void launch(void) {
    step();
    assert(!APP_MARK && app_panel.state == APP_WAIT);
    press(4);
    assert(app_panel.state == APP_RUNNING);
}
#ifdef LINK_FAST
/* Panel power-off during a launcher session: SCI4, both ISELRs and the DTC
 * keep their values with the clock stopped. The next start-up still links. */
static void leftover_test(void) {
    setup();
    modern = 1;
    R(0x8c060) = 0x20;
    SCR = 0x70;
    R(0x871e7) = R(0x871e8) = 1;
    R(0x8721c) = 0x80;
    R(0x8721d) = 1;
    link_mode = PROBE;
    for (unsigned i = 0; i < 4000 && !peer.accepted; i++) step();
    assert(peer.accepted && !k.wire_lost);
    link_mode = PROBE; /* the next poll offers 153,600: DTC and ring too */
    for (unsigned i = 0; i < 4000 && !fast.on; i++) step();
    assert(fast.on && ring.burst && !k.wire_lost && !fast.refused);
    setup(); /* a driven pin is still somebody else's port */
    R(0x8c000) = R(0x8c060) = 0x20;
    link_mode = PROBE;
    for (unsigned i = 0; i < 3000; i++) step();
    assert(!k.on && k.wire_lost && R(0x8c060) == 0x20);
}
#endif
int main(int argc, char **argv) {
    setup();
    if (argc == 2) {
        trace = fopen(argv[1], "wb");
        assert(trace);
    }
    R(0x12039) = '2';
    step();
    assert(!k.n);
    R(0x1203a) = '9'; /* 1.29 has no framebuffer mode */
    step();
    assert(!k.n && !panel_allowed());
    R(0x1203a) = '1'; /* later heads keep it */
    R(0x12039) = '3';
    assert(panel_allowed());
    R(0x1203a) = '0';
    assert(panel_allowed());
    L(BEACON_STATUS_ADDR + 8) = 1;
    step();
    assert(!k.n);
    L(BEACON_STATUS_ADDR + 8) = 0;
    R(APRS_UI_ADDR + offsetof(struct aprs_ui_state, owned)) = 1;
    step();
    assert(!k.n);
    R(APRS_UI_ADDR + offsetof(struct aprs_ui_state, owned)) = 0;
    k.passes = 90000;
    launch();
    R(0x1207a) = 2;
    for (unsigned i = 0; i < 1000 && !app_panel.len; i++)
        step();
    assert(app_panel.len && !APP_MARK);
    R(0x1207a) = 0;
    step();
    assert(APP_MARK == FBZ_MARK && APP_DIRTY);
    APP_MARK = 0;
    BLK(0x340) = 'A';
    BLK(0x341) = 'D';
    BLK(0x345) = 248;
    app_page(NULL, NULL);
    assert(!APP_MARK);
    BLK(0x345) = 199;
    APP_MARK = 1;
    app_page(NULL, NULL);
    assert(APP_MARK == 1);
    APP_MARK = 0;
    app_page(NULL, NULL);
    assert(APP_MARK == FBZ_MARK);
    fake_slots[0].len = 40;
    fake_slots[0].data[4] = END;
    L(0x1b728) = 1;
    for (unsigned i = 0; i < 100; i++)
        step();
    assert(!app_panel.sent && ax == 1);
    expect((struct app_state){0});
    printf("launcher %u passes / %u fragments\n", (unsigned)k.passes, (unsigned)app_panel.sent);
    press(7);
    expect((struct app_state){.cursor = 1});
    press(4);
    expect((struct app_state){.app = 2});
    press(6);
    expect((struct app_state){.app = 2, .cursor = 29});
    if (trace) {
        fclose(trace);
        trace = NULL;
    }
    for (unsigned i = 0; i < 3000; i++)
        step();
    assert(commits == 4 && app_panel.state == APP_RUNNING);
    press(12);
    expect((struct app_state){.cursor = 1});
    /* A menu step, including wraparound, must finish in one reply. */
    for (unsigned i = 0; i < 8; i++) {
        unsigned before = app_panel.sent;
        press(i < 4 ? 7 : 6);
        expect((struct app_state){.cursor = (i < 4 ? i + 2 : 8 - i) % 4});
        assert(app_panel.sent == before + 1);
    }
    R(0x13984) = 0;
    step();
    assert(!APP_MARK && APP_DIRTY && app_panel.state == APP_STOPPED);
    setup();
    launch();
    expect((struct app_state){0});
    drop = 1;
    for (unsigned i = 0; i < 3000; i++)
        step();
    assert(!APP_MARK && app_panel.state == APP_WAIT && APP_DIRTY);
    drop = 0;
    launch();
    expect((struct app_state){0});
    setup();
    launch();
    expect((struct app_state){0});
    R(0x12422) = 128;
    step();
    assert(!APP_MARK && app_panel.state == APP_STOPPED);
    setup();
    launch();
    uint8_t bad[] = {APP_LINK, APP_REPLY, 0, 0, 0, 3, 0, 0, 0x80, 0};
    panel_receive(bad, sizeof bad);
    assert(!app_panel.len);
    assert(!panel_end((uint8_t[]){0}, 1, 0));
    assert(!panel_end((uint8_t[]){253}, 1, 0));
    assert(!panel_end((uint8_t[]){128}, 1, 0));
    assert(!panel_end((uint8_t[]){252, 0}, 2, 5100));
    assert(!panel_end((uint8_t[]){252, 0, 252, 0, 252, 0, 252, 0, 252, 0, 252, 0, 252, 0}, 14, 0));
#ifdef LINK_FAST
    /* Everything above ran against a XIAO without burst support: at 9600. */
    assert(!most && !fast.on);
    for (gap_at = 0; gap_at < 2; gap_at++) {
        unsigned held = gap_at;
        setup();
        gap_at = held;
        modern = 1;
        launch();
        unsigned from = k.passes;
        expect((struct app_state){0});
        assert(fast.on && ring.burst && offers_seen == 1 && fast.switches == 1);
        printf("burst launcher %u passes / %u fragments\n", (unsigned)k.passes - from, (unsigned)app_panel.sent);
        assert(k.passes - from < 450); /* under 400 ms before the head's own time */
        press(7);
        from = k.passes;
        expect((struct app_state){.cursor = 1});
        assert(k.passes - from < 60);
        press(4);
        expect((struct app_state){.app = 2});
        press(12);
        expect((struct app_state){.cursor = 1});
        assert(!peer.errors && !fast.stalls && !fast.fallbacks);
    }
    assert(most > 100); /* a whole reply arrived inside one loop gap */
    gap_at = 0;
    /* Exit and relaunch inside the idle window: the rate is still up. */
    R(0x13984) = 0;
    step();
    assert(app_panel.state == APP_STOPPED && fast.on);
    R(0x13984) = 0x56;
    launch();
    expect((struct app_state){0});
    assert(offers_seen == 1);
    /* Exit for good: MAIN releases the DTC and SCI4, the XIAO follows. */
    R(0x13984) = 0;
    for (unsigned i = 0; i < 3000; i++)
        step();
    assert(!k.on && !fast.on && !ring.burst && speed.brr == LINK_BRR_SLOW && !speed.burst);
    assert(!registers[0x871e7] && !(registers[0x8721c] & 0x80) && !(R(0x8740c) & 1) && !SCR);
    /* Relaunch while only the XIAO is still fast: a repeated offer lands. */
    R(0x13984) = 0x56;
    launch();
    expect((struct app_state){0});
    offers_seen = 0;
    R(0x13984) = 0;
    while (fast.on)
        step();
    assert(speed.brr == LINK_BRR_FAST);
    for (unsigned i = 0; i < 200; i++)
        step();
    R(0x13984) = 0x56;
    launch();
    expect((struct app_state){0});
    assert(fast.on && offers_seen == 1 && app_panel.offers > 1);
    /* Lost accept: the session ends by its own timeout, having sent no input,
     * and once both sides are back at 9600 the next launch works. */
    setup();
    lose_accept = 1;
    launch();
    for (unsigned i = 0; i < 3000; i++)
        step();
    assert(!APP_MARK && app_panel.state == APP_WAIT && !app_polls && !app_panel.sent);
    lose_accept = 0;
    launch();
    expect((struct app_state){0});
    assert(fast.on);
    /* Lost reply while fast: closed, marker cleared, nothing repeated. */
    drop = 1;
    unsigned polls = app_polls;
    press(7);
    for (unsigned i = 0; i < 3000; i++)
        step();
    assert(!APP_MARK && app_panel.state == APP_WAIT && app_polls <= polls + 2);
    drop = 0;
    /* Leaving mid-offer strands neither the offer nor the rate. */
    setup();
    modern = 0;
    launch();
    for (unsigned i = 0; i < 20; i++)
        step();
    assert(fast.offered && ring.burst);
    R(0x13984) = 0;
    step();
    assert(!fast.offered && !fast.due && !ring.burst && !fast.on);
    /* MENU > Modchip: only the Apps row launches; a bare QUICK is the page's. */
    setup();
    modern = 1;
    R(0x13984) = MODCHIP_PAGE;
    COMP->launch = 1; /* left in RAM by an earlier module: dropped */
    step();
    step();
    assert(app_panel.state != APP_RUNNING && !COMP->launch && COMP->apps == LINK_COMP_APPS_READY);
    press(4);
    assert(app_panel.state != APP_RUNNING);
    /* The open page keeps the link polled and steps it up with a burst offer. */
    for (unsigned i = 0; i < 6000 && !fast.on; i++) {
        COMP->watch = 1;
        step();
    }
    assert(fast.on && ring.burst && offers_seen == 1);
    COMP->launch = 1;
    step();
    assert(app_panel.state == APP_RUNNING && COMP->apps == LINK_COMP_APPS_RUNNING && !COMP->launch);
    unsigned from = k.passes;
    expect((struct app_state){0});
    assert(offers_seen == 1 && k.passes - from < 400); /* reuses the link */
    press(7);
    expect((struct app_state){.cursor = 1});
    R(0x13984) = 1; /* Back popped the page */
    step();
    assert(!APP_MARK && APP_DIRTY && app_panel.state == APP_STOPPED && COMP->apps != LINK_COMP_APPS_RUNNING);
    /* Launch while the page's own offer is still unanswered. */
    setup();
    R(0x13984) = MODCHIP_PAGE;
    step();
    step();
    peer.accepted = 1;
    fast.last_ok = k.passes;
    k.passes += WATCH_POLL;
    COMP->watch = 1;
    step();
    assert(fast.offered && !fast.on);
    COMP->launch = 1;
    expect((struct app_state){0});
    assert(fast.on && offers_seen == 1);
    /* Refused while remote control is granted. */
    setup();
    R(0x13984) = MODCHIP_PAGE;
    remote_grant = 5000;
    step();
    step();
    assert(COMP->apps == LINK_COMP_APPS_BUSY);
    COMP->launch = 1;
    step();
    assert(app_panel.state != APP_RUNNING && !COMP->launch);
    puts("Modchip launch: row only, link reuse, offer in flight, stale and busy requests passed");
    leftover_test();
    puts("app burst: step-up, 10 ms loop gaps, relaunch, release, old peer and lost frames passed");
#endif
    puts(
        "app link: exact screens, delta, idle, stock priority, AX.25, guards, exit and timeout passed");
}
