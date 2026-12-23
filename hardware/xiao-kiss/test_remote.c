/* Host test: remote head input across the XIAO (remote_in.h) and the
 * link module, with simulated SCI4. */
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
static unsigned polls;
static uint8_t seq[4];
static uint32_t now_ms;
void host_tx(uint8_t b) {
    unsigned len = feed(&parser, b);
    if (!len) return;
    const uint8_t *ax;
    unsigned n;
    switch (link_rx_body(&rx, parser.data, len, &ax, &n)) {
    case LINK_EV_POLL: polls++; memcpy(seq, rx.challenge, 4); break;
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
    rin_key(&xin, 0x04, now_ms);                     /* QUICK */
    assert(answer() == 2); ticks(5);
    assert(EVT[0] == 0x1d && EVT[1] == 0x04);
    EVT[0] = 0x03; EVT[1] = 0x06;                    /* the real head took over */
    ticks(400);
    assert(EVT[0] == 0x03 && EVT[1] == 0x06 && !rin.active);
    EVT[0] = EVT[1] = 0;

    /* Hard keys on the shown screen: HOME on Home (03 02), DR on MENU (06 03). */
    rin_key_on(&xin, 0x03, 0x02, now_ms);
    assert(answer() == 2); ticks(5);
    assert(EVT[0] == 0x03 && EVT[1] == 0x02);
    ticks(600); assert(EVT[0] == 0 && xin.last_result == LINK_IN_APPLIED);
    rin_key_on(&xin, 0x06, 0x03, now_ms);
    assert(answer() == 2); ticks(5);
    assert(EVT[0] == 0x06 && EVT[1] == 0x03);
    ticks(600); assert(EVT[0] == 0 && xin.last_result == LINK_IN_APPLIED);

    /* Expiry: unauthorized again, inputs refused, polls stop, display stops. */
    rin.on = 1; rin.until = k.passes + 10;           /* module's own state */
    ticks(50);
    assert(!remote_active());
    id = rin_tap(&xin, 25, 118, now_ms); rin_decoded(&xin, id, 0x03, 0x12, now_ms);
    unsigned p = rx.polls, c = k.commits;
    ticks(10 * STATS_TICKS);
    assert(rx.polls == p && k.commits == c);
    assert(!rin_offerable(&xin, now_ms));          /* the XIAO looks on every poll/status */
    assert(xin.state == RIN_EMPTY && xin.expired >= 2);   /* never applied late */
    printf("remote input passed: applied %u, refused %u, busy %u, expired %u\n",
           (unsigned)xin.applied, (unsigned)xin.refused, (unsigned)xin.busy, (unsigned)xin.expired);
    return 0;
}
