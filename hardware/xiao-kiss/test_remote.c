/* Host test: remote head input across the XIAO (remote_in.h) and the
 * link module, with simulated SCI4. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define MODULE_HOST_TEST
#include "../../target/modules/aprsrx/afsk.h"
static unsigned listed, listed_len, set_pages;
static uint8_t listed_body[336];
static uint8_t registers[0x90000] __attribute__((aligned(16)));
static uint32_t words[0x90000 / 4];
static struct afsk_frame fake_slots[AFSK_SLOTS];
#include "main/link_rx.h"
#include "main/remote_in.h"

static struct parser parser;
static struct link_rx rx;
static struct rin xin;
static unsigned polls;
static uint8_t seq[4];
static uint32_t now_ms;
static unsigned states;
void host_tx(uint8_t b) {
    unsigned len = feed(&parser, b);
    if (!len) return;
    const uint8_t *ax;
    unsigned n;
    switch (link_rx_body(&rx, parser.data, len, &ax, &n)) {
    case LINK_EV_POLL: polls++; memcpy(seq, rx.challenge, 4); break;
    case LINK_EV_STATE: states++; break;
    case LINK_EV_SETTINGS: set_pages++; listed++; listed_len = n; memcpy(listed_body, ax, n); break;
    case LINK_EV_MEMORIES: listed++; listed_len = n; memcpy(listed_body, ax, n); break;
    case LINK_EV_INPUT_RESULT: rin_result(&xin, rx.in_id, rx.in_result); break;
    }
}
#include "../../target/modules/link0/link0.c"
#include "host_dtc.h"

#define EVT (&registers[0x12046])
static void ticks(unsigned n) { while (n--) { tick(); now_ms = k.passes * 1000u / 1130u; } }
/* Paced like the real XIAO: ~35 passes before it starts (30 ms UART read
 * timeout), then one byte per ~4 passes (1.04 ms byte + 2.5 ms gap). */
static void inject_paced(const uint8_t *w, unsigned n, unsigned per_byte) {
    ticks(35);
    for (unsigned j = 0; j < n; j++) { R(0x88265) = w[j]; SSR = 0xc4; tick(); SSR = 0x84; ticks(per_byte); }
}
/* Every frame: ~4 passes per byte (bridge.c send_to_main, 2.5 ms gap). At the
 * old 2-tick gap (per_byte 22) routine replies miss the 0.1 s poll and are refused. */
static void inject(const uint8_t *w, unsigned n) { inject_paced(w, n, 3); }
/* Answer the next poll with the pending input, as bridge.c does. */
static int answer(void) {
    unsigned before = polls;
    for (unsigned i = 0; i < 4 * STATS_TICKS && polls == before; i++) ticks(1);
    if (polls == before) return 0;
    uint8_t w[MAX_WIRE];
    if (!rin_offerable(&xin, now_ms)) { inject(w, link_reply(w, &rx, 1)); return 1; }
    inject(w, rin_offer(w, seq, &xin, now_ms));
    return 2;
}

int main(void) {
    words[0x80014 / 4] = 0xffff7f09;
    registers[0x88264] = 0x84;
    ticks(20000);
    assert(!rx.polls && !k.on);                      /* quiet, unauthorized: silent */

    /* A tap decoded by the head firmware waits for authorization: no polls yet. */
    uint16_t id = rin_tap(&xin, 25, 118, now_ms);
    assert(rin_decoded(&xin, id, 0x03, 0x12, now_ms));
    ticks(5000);
    assert(!rx.polls);

    /* Authorized over the debug cable: polls every ~0.5 s and the live screen streams. */
    assert(!rin_offerable(&xin, now_ms) && xin.expired == 1); /* stale tap dropped, never late */
    remote_grant = 1800u * 1130u;
    ticks(2);
    assert(remote_active());
    id = rin_tap(&xin, 25, 118, now_ms);
    assert(rin_decoded(&xin, id, 0x03, 0x12, now_ms));
    assert(answer() == 2);
    ticks(5);
    assert(EVT[0] == 0x03 && EVT[1] == 0x12);        /* pressed, like the real head */
    ticks(200);
    assert(EVT[0] == 0 && EVT[1] == 0);              /* released ~150 ms later */
    ticks(600);
    assert(xin.applied == 1 && xin.last_result == LINK_IN_APPLIED && xin.state == RIN_EMPTY);
    assert(k.commits > 0);                           /* display streams while authorized */

    /* Routine (slow-paced) replies must still be accepted at the remote poll rate. */
    {
        unsigned acc = peer.accepted, inv = peer.invalid;
        for (int i = 0; i < 5; i++) assert(answer() == 1);
        ticks(300);
        assert(peer.accepted >= acc + 5 && peer.invalid == inv);
    }

    /* The re-offer of an applied id is acknowledged, not pressed again. */
    {
        uint8_t w[MAX_WIRE];
        xin.state = RIN_READY; /* as if the RESULT were lost */
        unsigned before = polls;
        while (polls == before) ticks(1);
        inject(w, rin_offer(w, seq, &xin, now_ms));
        ticks(5);
        assert(EVT[0] == 0);                       /* not pressed again */
        ticks(600);
        assert(xin.applied == 2);                  /* acknowledged as applied */
    }

    /* Refusals: a non-whitelisted hard key, and anything while the real head is pressing. */
    rin_key(&xin, 0x08, now_ms);                     /* unknown hard key */
    assert(answer() == 2); ticks(600);
    assert(xin.refused == 1 && EVT[0] == 0);
    EVT[0] = 0x03; EVT[1] = 0x30;                    /* the real head is held */
    id = rin_tap(&xin, 160, 40, now_ms); rin_decoded(&xin, id, 0x03, 0x12, now_ms);
    assert(answer() == 2); ticks(600);
    assert(xin.busy == 1 && EVT[0] == 0x03 && EVT[1] == 0x30);   /* untouched */
    EVT[0] = EVT[1] = 0;

    /* A press is released only if the bytes are still ours. */
    rin_key(&xin, 0x01, now_ms);                     /* MENU */
    assert(answer() == 2); ticks(5);
    assert(EVT[0] == 0x1d && EVT[1] == 0x01);
    EVT[0] = 0x03; EVT[1] = 0x06;                    /* the real head took over */
    ticks(400);
    assert(EVT[0] == 0x03 && EVT[1] == 0x06 && !rin.active);
    EVT[0] = EVT[1] = 0;

    /* On screen 1D (our APRS and Modchip pages) only MENU: QUICK and the Auto and
     * Beacon buttons can arm TX. A stale or wrong class in the offer is no way in. */
    {
        static const uint8_t arms[][2] = {{0x1d, 0x04}, {0x1d, 0x0a}, {0x1d, 0x0c}, {0x03, 0x04}, {0x06, 0x0a}, {0x03, 0x12}};
        unsigned was = xin.refused;
        registers[0xce9] = 0x1d;
        for (unsigned i = 0; i < 6; i++) {
            rin_key_on(&xin, arms[i][0], arms[i][1], now_ms);
            assert(answer() == 2); ticks(5); assert(!EVT[0] && !EVT[1]);
            ticks(600); assert(xin.refused == was + i + 1);
        }
        rin_key(&xin, 0x01, now_ms); assert(answer() == 2); ticks(5); assert(EVT[0] == 0x1d && EVT[1] == 0x01);
        ticks(600); registers[0xce9] = 0;
    }

    /* Hard keys on the shown screen: HOME on Home (03 02), DR on MENU (06 03). */
    rin_key_on(&xin, 0x03, 0x02, now_ms);
    assert(answer() == 2); ticks(5);
    assert(EVT[0] == 0x03 && EVT[1] == 0x02);
    ticks(600); assert(EVT[0] == 0 && xin.last_result == LINK_IN_APPLIED);
    rin_key_on(&xin, 0x06, 0x03, now_ms);
    assert(answer() == 2); ticks(5);
    assert(EVT[0] == 0x06 && EVT[1] == 0x03);
    ticks(600); assert(EVT[0] == 0 && xin.last_result == LINK_IN_APPLIED);

    /* STATE: what the display block and the stock words say, ~5 a second. */
    {
        registers[0x670] = 0x08; registers[0x671] = 0x9b; registers[0x672] = 0x37; registers[0x673] = 0x70;
        registers[0x13981] = 0x2f; registers[0x13982] = 0x27; registers[0x6a5] = 0x80;
        registers[0x1397b] = 0xcb; registers[BLOCK_ADDR + 0x55] = 4;
        memcpy(&registers[BLOCK_ADDR + 0x12a], "WB7DOB          A73   ", 22);
        registers[0x1233a] = 89; registers[0x1233e] = 7;   /* bank and plain memory numbers */
        unsigned before = states;
        ticks(1130);
        assert(states >= before + 3 && states <= before + 6);
        assert(rx.state[LINK_STATE_SCREEN] == 4 && rx.state[LINK_STATE_FLAGS] == (LINK_STATE_MAIN_B | LINK_STATE_EDIT_SURE));
        const uint8_t *a = rx.state + LINK_STATE_SIDES, *b = a + LINK_STATE_SIDE_LEN;
        assert(link_be32(a) == 144390000u && a[4] == 0x2f && !a[5] && b[5] == 1 && !memcmp(b + 8, "WB7DOB", 6) &&
               !memcmp(b + 24, "A73", 3) && b[31] == 89);
        registers[0x13982] = 0x23; ticks(600);
        assert(rx.state[LINK_STATE_SIDES + LINK_STATE_SIDE_LEN + 31] == 7);
        registers[0x13982] = 0x27;
    }
    /* Knobs: the click counter moves by exactly the request, once, and only
     * when stock has taken the previous clicks and is not transmitting. */
    {
        volatile uint8_t *dial = &registers[0x12049], *used = &registers[0x12005];
        dial[0] = used[0] = 1; dial[1] = used[1] = 0;
        unsigned applied = xin.applied, refused = xin.refused, busy = xin.busy;
        rin_key_on(&xin, 0x40, (uint8_t)-3, now_ms); assert(answer() == 2); ticks(300);
        assert(dial[0] == 0xfe && dial[1] == 0 && !EVT[0] && xin.applied == applied + 1);
        xin.state = RIN_READY; xin.at_ms = now_ms; assert(answer() == 2); ticks(300); /* RESULT lost: offered again */
        assert(dial[0] == 0xfe && xin.applied == applied + 2);
        rin_key_on(&xin, 0x40, 1, now_ms); assert(answer() == 2); ticks(300);
        assert(dial[0] == 0xfe && xin.busy == busy + 1);           /* not consumed yet */
        used[0] = dial[0];
        rin_key_on(&xin, 0x41, 2, now_ms); assert(answer() == 2); ticks(300);
        assert(!dial[1] && xin.refused == refused + 1);            /* memories: one at a time */
        rin_key_on(&xin, 0x40, 21, now_ms); assert(answer() == 2); ticks(300);
        assert(dial[0] == 0xfe && xin.refused == refused + 2);
        registers[0x12422] = 0x80;
        rin_key_on(&xin, 0x41, 1, now_ms); assert(answer() == 2); ticks(300);
        assert(!dial[1] && xin.busy == busy + 2);                  /* transmitting */
        registers[0x12422] = 0;
        rin_key_on(&xin, 0x41, 1, now_ms); assert(answer() == 2); ticks(300);
        assert(dial[1] == 1 && dial[0] == 0xfe);
        used[1] = 1;
    }

    /* SET: handed to the resident, reported when it is done, never run twice. */
    {
        unsigned applied = xin.applied, refused = xin.refused, results = xin.last_id;
        volatile struct link_companion *c = COMP;
        rin_set(&xin, 1, 1, 146520000u, now_ms); assert(answer() == 2); ticks(300);
        assert(c->set_state == LINK_SET_REQUESTED && c->set_what == 1 && c->set_side == 1 && !EVT[0]);
        assert(link_be32((const uint8_t *)&c->set_value) == 146520000u && xin.last_id == results); /* no answer yet */
        xin.state = RIN_READY; assert(answer() == 2); ticks(300);   /* offered again while it waits */
        assert(xin.last_id == results);
        c->set_result = LINK_IN_APPLIED; c->set_state = LINK_SET_DONE; ticks(300);
        assert(xin.applied == applied + 1 && xin.last_id == xin.id);
        xin.state = RIN_READY; xin.at_ms = now_ms; assert(answer() == 2); ticks(300); /* RESULT lost */
        assert(c->set_state == LINK_SET_DONE && xin.applied == applied + 2);
        rin_set(&xin, 2, 0, 999, now_ms); assert(answer() == 2); ticks(300);
        c->set_result = LINK_IN_REFUSED; c->set_state = LINK_SET_DONE; ticks(300);
        assert(xin.refused == refused + 1);
        ticks(1130); assert(xin.refused == refused + 1);
        /* Done, RESULT lost, and the grant ends before it is offered again: still what became of it. */
        rin_set(&xin, 20, 9, 1, now_ms); assert(answer() == 2); ticks(300);
        c->set_result = LINK_IN_UNVERIFIED; c->set_state = LINK_SET_DONE; ticks(300);
        assert(xin.last_result == LINK_IN_UNVERIFIED);
        uint8_t again[LINK_INPUT_SET_LEN] = {LINK_T_INPUT, LINK_INPUT_SET, peer.seq[0], peer.seq[1], peer.seq[2], peer.seq[3],
            (uint8_t)(xin.id >> 8), (uint8_t)xin.id, 20, 9, 0, 0, 0, 1};
        const uint8_t on = rin.on; const unsigned none = rin.unauthorized;
        rin.on = 0; assert(!remote_active());
        peer.pending = 1; peer.last = k.passes;
        assert(take_input(again, sizeof again) && rin.result_due && rin.result == LINK_IN_UNVERIFIED && c->set_state == LINK_SET_DONE);
        again[7]++; peer.pending = 1;                              /* a new one is not taken */
        assert(take_input(again, sizeof again) && rin.result == LINK_IN_UNAUTHORIZED && rin.unauthorized == none + 1 && c->set_state == LINK_SET_DONE);
        rin.result_due = 0; rin.on = on;
    }

    /* A body the resident left goes out once, whole. */
    {
        volatile struct link_companion *c = COMP;
        for (unsigned i = 0; i < 28; i++) registers[LINK_LIST_ADDR + i] = (uint8_t)(i * 7 + (i % 5 ? 0 : 0xc0));
        c->list_type = LINK_LIST_MEMORIES; c->list_len = 28; ticks(600);
        assert(listed == 1 && listed_len == 28 && !c->list_len && !memcmp(listed_body, &registers[LINK_LIST_ADDR], 28));
        ticks(600); assert(listed == 1 && !set_pages);
        c->list_type = LINK_LIST_SETTINGS; c->list_len = 26; ticks(600);
        assert(listed == 2 && set_pages == 1 && listed_len == 26 && !memcmp(listed_body, &registers[LINK_LIST_ADDR], 26)); listed = 1;
    }

    /* STATE version 4: raw record bytes, monitor, skip, power, scan, overlay, levels. */
    {
        uint8_t *rec = &registers[0x122a1 + 57];
        rec[4] = 0; rec[5] = 0x09; rec[6] = 0x27; rec[7] = 0xc0; rec[12] = 0x08; rec[14] = 0xa3;
        registers[0x1233a] = 9; registers[0x12339] = 0; /* side B, memory 9 */
        registers[0x13982] = 0x27;                 /* memory mode, no bank */
        registers[0x103e3] = 2; registers[0x1396b] = 2; registers[0x1396c] = 1;
        for (unsigned i = 0; i < 33; i++) { /* made-up tables: steps of 7 and of 5 */
            registers[0x8f1c9 + i] = (uint8_t)(i * 7); registers[0x8f191 + i] = (uint8_t)(i * 5);
        }
        registers[0x122b0] = 103; registers[0x122b0 + 57] = 12;
        registers[0x13d79] = 0; registers[0x13d7a] = 8; registers[0x13d7b] = 160; registers[0x13d7c] = 255;
        ticks(600);
        const uint8_t *l = rx.state + LINK_STATE_LEVELS;
        assert(l[0] == 103 && l[1] == 0 && l[2] == 32 && l[3] == 12 && l[4] == 2 && l[5] == 32);
        const uint8_t *x = rx.state + LINK_STATE_LEN + LINK_STATE_EXT_SIDE_LEN;
        assert(rx.state[1] == LINK_STATE_V4 && !memcmp(x, rec + 4, 11) && !x[11] && x[12] == 1);
        assert(rx.state[LINK_STATE_POWER] == 2 && rx.state[LINK_STATE_POWER + 1] == 1);
        assert(!rx.state[LINK_STATE_SCAN] && !rx.state[LINK_STATE_OVERLAY]);
        registers[0x10460] = 2;
        registers[0x1397f + 1] |= 0x40; registers[0x1397e] |= 0x80; registers[0x13ed6] = 9;
        ticks(600);
        assert(x[11] == 1 && x[12] == 2 && rx.state[LINK_STATE_SCAN] == 2 && rx.state[LINK_STATE_OVERLAY] == 2);
        registers[0xb44] = 0x1d; ticks(600); assert(rx.state[LINK_STATE_OVERLAY] == 1); registers[0xb44] = 0;
        registers[0x1397f + 1] &= (uint8_t)~0x40; registers[0x1397e] &= 0x7f; registers[0x13ed6] = 0;
    }

    /* Home soft keys: only listed labels reach stock; MW, DTMF, VOICE and
     * anything unknown are refused, whatever asked for the tap. */
    {
        uint8_t *keys = &registers[HOST_HOME_KEYS];
        static const uint8_t ok[] = {0, 1, 2, 4, 5, 6, 9, 10, 11, 12, 14, 15, 21};
        static const uint8_t no[] = {3, 7, 8, 13, 16, 18, 22, 24, 33, 255};
        unsigned applied = xin.applied, refused = xin.refused;
        for (unsigned i = 0; i < sizeof no; i++) {
            memset(keys, 1, 5); keys[i % 5] = no[i];
            rin_key_on(&xin, (uint8_t)(1 + i % 4), (uint8_t)(0x13 + i % 5), now_ms);
            assert(answer() == 2); ticks(600);
            assert(!EVT[0] && !EVT[1] && xin.refused == ++refused);
        }
        for (unsigned i = 0; i < sizeof ok; i++) {
            memset(keys, 7, 5); keys[i % 5] = ok[i];
            rin_key_on(&xin, 3, (uint8_t)(0x13 + i % 5), now_ms);
            assert(answer() == 2); ticks(5); assert(EVT[0] == 3 && EVT[1] == 0x13 + i % 5);
            ticks(600); assert(!EVT[0] && xin.applied == ++applied);
        }
        memset(keys, 7, 5);                            /* the F key and swap-main are not soft keys */
        rin_key_on(&xin, 3, 0x12, now_ms); assert(answer() == 2); ticks(600);
        rin_key_on(&xin, 4, 0x20, now_ms); assert(answer() == 2); ticks(600);
        assert(xin.applied == applied + 2);
    }

    /* The XIAO restarts in the middle of a reply: MAIN keeps the part and stops polling, until a lone END. */
    {
        uint8_t w[MAX_WIRE]; uint32_t polled_at = now_ms;
        assert(answer() == 1); ticks(300);
        unsigned len = link_reply(w, &rx, 1);
        inject(w, len - 3);
        ticks(1130); unsigned dead = polls, seen = states, bad = peer.invalid;
        ticks(20 * 1130);
        assert(polls == dead && states > seen + 60);           /* deaf to us, still talking */
        assert(link_stuck(&polled_at, now_ms) && !link_stuck(&polled_at, now_ms) && !link_stuck(&polled_at, now_ms + LINK_STUCK_MS - 1));
        const uint8_t end = END; inject(&end, 1); ticks(1130);
        assert(polls > dead + 5 && peer.invalid == bad);
        unsigned ok = peer.accepted; assert(answer() == 1); ticks(300); assert(peer.accepted == ok + 1);
    }

    /* Expiry: unauthorized again, inputs refused, polls stop, display stops. */
    rin.on = 1; rin.until = k.passes + 10;           /* module's own state */
    ticks(50);
    assert(!remote_active());
    id = rin_tap(&xin, 25, 118, now_ms); rin_decoded(&xin, id, 0x03, 0x12, now_ms);
    unsigned p = rx.polls, c = k.commits, st = states;
    ticks(10 * STATS_TICKS);
    assert(rx.polls == p && k.commits == c && states == st);
    assert(!rin_offerable(&xin, now_ms));          /* the XIAO looks on every poll/status */
    assert(xin.state == RIN_EMPTY && xin.expired >= 2);   /* never applied late */
    printf("remote input passed: applied %u, refused %u, busy %u, expired %u\n",
           (unsigned)xin.applied, (unsigned)xin.refused, (unsigned)xin.busy, (unsigned)xin.expired);
    return 0;
}
