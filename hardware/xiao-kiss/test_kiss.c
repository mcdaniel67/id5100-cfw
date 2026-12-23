/* Host test: the phone KISS TNC across the XIAO and the link module.
 *   phone KISS writes (fragmented, disconnected) -> phone_kiss.h outbox -> offer on a
 *   real poll -> paced bytes into the module's SCI4 receiver -> mailbox,
 *   checked with the resident's own CRC and validation -> resident verdicts ->
 *   RESULT frames -> outbox.
 * The resident runner itself is covered by target/service/test_msgtx.c. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MODULE_HOST_TEST
#include "../../target/modules/aprsrx/afsk.h"
static uint8_t registers[0x90000] __attribute__((aligned(16)));
static uint32_t words[0x90000 / 4];
static struct afsk_frame fake_slots[AFSK_SLOTS];
#include "main/link_rx.h"
#include "main/phone_kiss.h"
#include "main/radio_api.h"
#include "../../target/phone_frame.h"
#include "../../target/test_ui_frame.h"

static struct parser parser;
static struct link_rx rx;
static struct pout out;
static struct pkiss pk;
static uint32_t now_ms, skew_ms; /* XIAO clock = module passes + simulated waits */
static unsigned polls_seen, results_seen;
static uint8_t poll_seq[4];

void host_tx(uint8_t b) {
    unsigned len = feed(&parser, b);
    if (!len) return;
    const uint8_t *ax;
    unsigned n;
    switch (link_rx_body(&rx, parser.data, len, &ax, &n)) {
    case LINK_EV_POLL: polls_seen++; memcpy(poll_seq, rx.challenge, 4); break;
    case LINK_EV_MSG_RESULT:
        results_seen++;
        pout_result(&out, rx.msg_req_id, rx.msg_state, rx.msg_result, now_ms);
        break;
    }
}
#include "../../target/modules/link0/link0.c"
#include "host_dtc.h"

#define BOXP ((struct link_msg_box *)&registers[LINK_MSG_BOX_ADDR])
#define MST ((struct link_msg_state *)&registers[LINK_MSG_STATE_ADDR])

static void idle_sci(void) {
    words[0x80014 / 4] = 0xffff7f09;
    registers[0x88264] = 0x84;
}
static void ticks(unsigned n) {
    while (n--) { tick(); now_ms = k.passes * 1000u / 1130u + skew_ms; }
}
/* XIAO -> MAIN, paced like reply_to_main(): one byte per few passes. */
static void inject(const uint8_t *w, unsigned n, unsigned flip) {
    for (unsigned j = 0; j < n; j++) {
        R(0x88265) = w[j] ^ (j == flip ? 0x01 : 0);
        SSR = 0xc4;
        tick();
        SSR = 0x84;
        ticks(3);
    }
}
/* Wait for the next poll, then answer it the way bridge.c does. */
static int answer_poll(int corrupt) {
    unsigned before = polls_seen;
    for (unsigned i = 0; i < 4 * STATS_TICKS && polls_seen == before; i++) ticks(1);
    if (polls_seen == before) return 0;
    uint8_t wire[MAX_WIRE];
    unsigned n;
    struct pout_entry *e = pout_next(&out, now_ms);
    if (e) n = pout_offer(wire, poll_seq, &out, e, now_ms);
    else n = link_reply(wire, &rx, 1);
    inject(wire, n, corrupt ? 20 : ~0u);
    ticks(50);
    return e ? 2 : 1;
}

/* --- phone side ------------------------------------------------------------------- */
static unsigned kiss(uint8_t *w, const uint8_t *f, unsigned n, uint8_t cmd) {
    unsigned m = 0;
    w[m++] = END; w[m++] = cmd;
    for (unsigned i = 0; i < n; i++) m = stuff(w, m, f[i]);
    w[m++] = END;
    return m;
}
static int last_reason;
/* BLE writes of `frag` bytes; frag 0 = random 1..20. */
static void phone_writes(const uint8_t *w, unsigned n, unsigned frag) {
    for (unsigned i = 0; i < n;) {
        unsigned c = frag ? frag : 1 + (unsigned)rand() % 20;
        if (c > n - i) c = n - i;
        for (unsigned j = 0; j < c; j++) {
            const uint8_t *f; unsigned len;
            int r = pkiss_feed(&pk, w[i + j], &f, &len);
            if (r == PKISS_OK) last_reason = pout_add_frame(&out, f, len, now_ms);
            else if (r == PKISS_NOT_DATA || (r == PKISS_COMMAND && !radio_is_request(f, len))) { out.reasons[PKISS_NOT_DATA]++; last_reason = PKISS_NOT_DATA; }
        }
        i += c;
    }
}
static int phone(const char *src, unsigned ssid, const char *info) {
    uint8_t w[400];
    struct link_msg_req q = ui_frame(src, ssid, info);
    last_reason = -1;
    phone_writes(w, kiss(w, q.frame, q.len, 0x00), 0);
    return last_reason;
}

/* --- the resident, reduced to its verdicts (test_msgtx.c covers the runner) --- */
static unsigned resident_accept(void) {
    struct aprs_config c;
    aprs_config_default(&c);
    memcpy(c.source.call, "TEST01", 7);
    if (BOXP->magic != LINK_MSG_BOX_MAGIC || BOXP->state != LINK_BOX_OFFERED) return 99;
    assert(BOXP->crc == phone_frame_crc(&BOXP->req));       /* module CRC == resident CRC */
    unsigned code = phone_frame_validate(&BOXP->req, &c.source);
    BOXP->result = (uint8_t)code;
    BOXP->state = code ? LINK_BOX_REJECTED : LINK_BOX_ACCEPTED;
    return code;
}

int main(void) {
    srand(5100);
    idle_sci();

    /* Quiet and unauthorized: no polls at all, so nothing can be offered. */
    ticks(20000);
    assert(!rx.polls && !k.on);

    /* --- KISS from the phone ------------------------------------------------------- */
    {   /* TXDELAY and APRSdroid's frequency command are not frames */
        uint8_t w[8] = {END, 0x01, 0x20, END}, freq[8] = {END, 0x06, 0xea, 8, 0x9b, 0x37, 0x70, END};
        last_reason = -1; phone_writes(w, 4, 1);
        assert(last_reason == PKISS_NOT_DATA);
        last_reason = -1; phone_writes(freq, 8, 0);
        assert(last_reason == PKISS_NOT_DATA);
    }
    {   /* too long for one transmission, too short to be a frame */
        uint8_t f[200], w[400];
        memset(f, 'x', sizeof f);
        last_reason = -1; phone_writes(w, kiss(w, f, LINK_FRAME_MAX + 1, 0), 0);
        assert(last_reason == PKISS_BAD_LENGTH);
        last_reason = -1; phone_writes(w, kiss(w, f, 16, 0), 0);
        assert(last_reason == PKISS_BAD_LENGTH);
    }
    {   /* BLE drops mid-frame: the half frame is discarded, the next one is whole. */
        uint8_t w[400];
        struct link_msg_req q = ui_frame("TEST01", 7, ":W7XYZ    :cut off{9");
        last_reason = -1; phone_writes(w, kiss(w, q.frame, q.len, 0) / 2, 0);
        pkiss_reset(&pk);
        assert(last_reason == -1 && out.queued == 0);
    }
    /* Whole frames, fragmented arbitrarily, with bytes KISS must escape. */
    char longest[LINK_FRAME_MAX + 1];
    memset(longest, 'y', LINK_FRAME_MAX); longest[LINK_FRAME_MAX] = 0;
    longest[0] = '>'; longest[5] = (char)0xc0; longest[6] = (char)0xdb; longest[60] = (char)0xdc;
    assert(phone("TEST01", 7, longest) == PKISS_OK);
    assert(phone("TEST01", 7, longest) == PKISS_DUP);                          /* still pending */
    assert(phone("TEST01", 7, "!4700.00N/12200.00W>phone") == PKISS_OK);
    assert(phone("K7ABC", 1, ">not my radio") == PKISS_OK);                    /* resident refuses */
    assert(phone("TEST01", 7, "}K7ABC>APRS:relayed") == PKISS_OK);             /* resident refuses */
    assert(phone("TEST01", 7, ">one too many") == PKISS_FULL);
    assert(out.queued == 4);

    /* --- the radio turns the TNC on ('M' on the debug cable sets this resident state) ---- */
    MST->magic = LINK_MSG_STATE_MAGIC;
    MST->authorized = 1;

    /* 1st offer: the longest frame, whole. The resident validates the module's mailbox copy. */
    assert(answer_poll(0) == 2);
    assert(mb.offers == 1 && BOXP->state == LINK_BOX_OFFERED);
    {
        struct link_msg_req want = ui_frame("TEST01", 7, longest);
        assert(want.len == LINK_FRAME_MAX && !memcmp((void *)&BOXP->req, &want, sizeof want));
    }
    assert(resident_accept() == LINK_MSG_OK);
    ticks(500);
    assert(out.accepted == 1 && out.e[0].state == POUT_ACCEPTED);
    /* While accepted, the XIAO offers nothing else (one at a time). */
    assert(answer_poll(0) == 1);
    /* RF done (mocked): SENT reaches the outbox. */
    BOXP->state = LINK_BOX_SENT;
    ticks(500);
    assert(out.sent == 1 && out.e[0].state == POUT_FREE);

    /* 2nd: the position. A corrupted offer is dropped by CRC; the same req_id is re-offered. */
    assert(answer_poll(1) == 2);
    assert(mb.offers == 1 && BOXP->state == LINK_BOX_SENT);
    skew_ms += POUT_REOFFER_MS; now_ms += POUT_REOFFER_MS;
    assert(answer_poll(0) == 2);
    assert(mb.offers == 2 && BOXP->req.frame[23] == '!');
    assert(resident_accept() == LINK_MSG_OK);
    BOXP->state = LINK_BOX_SENT;
    ticks(500);
    assert(out.sent == 2);

    /* 3rd: identity mismatch, refused by the resident and reported. */
    assert(answer_poll(0) == 2);
    assert(resident_accept() == LINK_MSG_IDENTITY);
    ticks(500);
    assert(out.rejected == 1 && rx.msg_result == LINK_MSG_IDENTITY);

    /* The module never overwrites an offered/accepted request: it answers BUSY,
     * and the XIAO backs off and offers again later. */
    BOXP->state = LINK_BOX_ACCEPTED; BOXP->req_id = 0x7777;
    unsigned busy = mb.offer_busy;
    assert(answer_poll(0) == 2);
    ticks(500);
    assert(mb.offer_busy == busy + 1 && rx.msg_result == LINK_MSG_BUSY && BOXP->req_id == 0x7777);
    assert(out.e[3].state == POUT_QUEUED || out.e[0].state == POUT_QUEUED ||
           out.e[1].state == POUT_QUEUED || out.e[2].state == POUT_QUEUED);
    BOXP->state = LINK_BOX_FAILED;                     /* that other request ended */
    assert(answer_poll(0) == 1);                       /* still in backoff */
    skew_ms += POUT_BACKOFF_MS; now_ms += POUT_BACKOFF_MS;
    assert(answer_poll(0) == 2);
    assert(resident_accept() == LINK_MSG_INVALID);     /* the relayed frame */
    ticks(500);
    assert(out.rejected == 2);

    /* An offer that misses its poll window is refused by the module. */
    {
        struct pout_entry e = {0};
        uint8_t w[MAX_WIRE], stale[4] = {1, 2, 3, 4};
        e.q = ui_frame("TEST01", 7, ">hi");
        e.req_id = 900; e.state = POUT_QUEUED;
        unsigned inv = mb.offer_invalid;
        inject(w, pout_offer(w, stale, &out, &e, now_ms), ~0u);
        ticks(50);
        assert(mb.offer_invalid == inv + 1 && BOXP->req_id != 900);
    }

    /* Expiry: a request never offered within its lifetime is dropped, not sent late. */
    assert(phone("TEST01", 7, ">too late") == PKISS_OK);
    skew_ms += POUT_TTL_MS; now_ms += POUT_TTL_MS;
    assert(!pout_next(&out, now_ms) && out.expired == 1);

    /* Switched off: quiet again, no more polls. */
    MST->authorized = 0;
    ticks(2 * STATS_TICKS);
    unsigned p = rx.polls;
    ticks(10 * STATS_TICKS);
    assert(rx.polls == p);

    printf("phone KISS transport passed: %u polls, %u offers, %u results\n", (unsigned)rx.polls,
           (unsigned)mb.offers, results_seen);
    return 0;
}
