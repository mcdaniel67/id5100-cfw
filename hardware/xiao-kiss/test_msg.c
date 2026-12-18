/* Host test: phone APRS messaging across the XIAO and the link2 module.
 *   phone KISS writes (fragmented, disconnected) -> phone_msg.h outbox -> offer on a
 *   real link2 poll -> paced bytes into the module's SCI4 receiver -> mailbox,
 *   checked with the resident's own CRC and validation -> resident verdicts ->
 *   RESULT frames -> outbox.
 * The resident runner itself is covered by target/service/test_msgtx.c.
 *   cc -std=c11 -fsanitize=address,undefined -DLINK_DUPLEX -DLINK_MSG test_msg.c \
 *      ../../target/aprs_message.c ../../target/aprs_packet.c */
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
#include "main/phone_msg.h"
#include "../../target/aprs_message.h"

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

/* --- phone side: an AX.25 UI frame in KISS, as APRSdroid writes it ------------- */
static unsigned ax25(uint8_t *f, const char *src, unsigned ssid, const char *info) {
    const char *dst = "APDR17";
    unsigned n = 0, i;
    for (i = 0; i < 6; i++) f[n++] = (uint8_t)((i < strlen(dst) ? dst[i] : ' ') << 1);
    f[n++] = 0xe0;
    for (i = 0; i < 6; i++) f[n++] = (uint8_t)((i < strlen(src) ? src[i] : ' ') << 1);
    f[n++] = (uint8_t)(0x60 | ssid << 1);
    const char *digi = "WIDE1";
    for (i = 0; i < 6; i++) f[n++] = (uint8_t)((i < 5 ? digi[i] : ' ') << 1);
    f[n++] = 0x63 | 1 << 1; /* WIDE1-1, last address */
    f[n++] = 0x03; f[n++] = 0xf0;
    memcpy(f + n, info, strlen(info)); n += (unsigned)strlen(info);
    return n;
}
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
            if (r == PMSG_OK) last_reason = pout_add_frame(&out, f, len, now_ms);
            else if (r == PMSG_NOT_DATA) { out.reasons[PMSG_NOT_DATA]++; last_reason = PMSG_NOT_DATA; }
        }
        i += c;
    }
}
static int phone(const char *src, unsigned ssid, const char *info) {
    uint8_t f[400], w[900];
    last_reason = -1;
    phone_writes(w, kiss(w, f, ax25(f, src, ssid, info), 0x00), 0);
    return last_reason;
}

/* --- the resident, reduced to its verdicts (test_msgtx.c covers the runner) --- */
static void synthetic_station(struct aprs_config *c) {
    memset(c, 0, sizeof *c);
    memcpy(c->source.call, "NOCALL", 6);
    memcpy(c->destination.call, "AP5100", 6);
    memcpy(c->path[0].call, "WIDE1", 5);
    c->path[0].ssid = 1;
    c->path_count = 1;
    c->table = '/';
    c->symbol = '>';
    c->no_fix_manual = 0;
}
static unsigned resident_accept(void) {
    struct aprs_config c;
    struct aprs_call src;
    synthetic_station(&c); /* explicit synthetic station: NOCALL, empty comment */
    if (BOXP->magic != LINK_MSG_BOX_MAGIC || BOXP->state != LINK_BOX_OFFERED) return 99;
    assert(BOXP->crc == aprs_message_crc(&BOXP->req));       /* module CRC == resident CRC */
    unsigned code = aprs_message_validate(&BOXP->req, &c.source, &src);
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

    /* --- phone-side parsing and filtering ---------------------------------------- */
    assert(phone("NOCALL", 7, "!1234.56N/00123.45E>position beacon") == PMSG_NOT_MESSAGE);
    assert(phone("NOCALL", 7, ">status text") == PMSG_NOT_MESSAGE);
    assert(phone("NOCALL", 7, ":W7XYZ    :rej12") == PMSG_REJ);
    assert(phone("NOCALL", 7, ":W7XYZ    :reply-ack{MM}AA") == PMSG_BAD_ID);
    assert(phone("NOCALL", 7, ":W7XYZ    :pipe|text{1") == PMSG_BAD_TEXT);
    assert(phone("NOCALL", 7, ":W7 XYZ   :gap{1") == PMSG_BAD_ADDRESSEE);
    assert(phone("NOCALL", 7, ":W7XYZ    :{1") == PMSG_BAD_TEXT);
    {
        char longmsg[100] = ":W7XYZ    :";
        memset(longmsg + 11, 'x', 68);
        assert(phone("NOCALL", 7, longmsg) == PMSG_BAD_TEXT);
    }
    {   /* another KISS command (TXDELAY) is not a frame */
        uint8_t w[8] = {END, 0x01, 0x20, END};
        last_reason = -1; phone_writes(w, 4, 1);
        assert(last_reason == PMSG_NOT_DATA);
    }
    {   /* escaped bytes in a non-message frame decode, and do not disturb the next */
        uint8_t f[64] = {0}, w[200];
        unsigned n = ax25(f, "NOCALL", 7, "T#001,\xc0\xdb");
        last_reason = -1; phone_writes(w, kiss(w, f, n, 0), 3);
        assert(last_reason == PMSG_NOT_MESSAGE);
    }
    assert(out.queued == 0);

    /* BLE drops mid-frame: the half frame is discarded, the next one is whole. */
    {
        uint8_t f[200], w[400];
        unsigned n = kiss(w, f, ax25(f, "NOCALL", 7, ":W7XYZ    :cut off{9"), 0);
        last_reason = -1; phone_writes(w, n / 2, 0);
        pkiss_reset(&pk);
        assert(last_reason == -1 && out.queued == 0);
    }
    /* Valid ones, fragmented arbitrarily; lowercase addressee normalized. */
    assert(phone("NOCALL", 7, ":w7xyz    :hello from the truck{12") == PMSG_OK);
    assert(phone("NOCALL", 7, ":W7XYZ    :hello from the truck{12") == PMSG_DUP);   /* still pending */
    assert(phone("NOCALL", 7, ":W7XYZ    :ackA7") == PMSG_OK);
    assert(phone("K7ABC", 1, ":W7XYZ    :not my radio{3") == PMSG_OK);          /* resident refuses */
    assert(phone("NOCALL", 7, ":BLN1     :bulletin") == PMSG_OK);                /* resident refuses */
    assert(phone("NOCALL", 7, ":W7XYZ    :one too many{4") == PMSG_FULL);
    assert(out.queued == 4 && out.e[0].q.addressee[0] == 'W' && out.e[0].q.addressee[1] == '7');

    /* --- the radio authorizes ('M' on the debug cable sets this resident state) ---- */
    MST->magic = LINK_MSG_STATE_MAGIC;
    MST->authorized = 1;

    /* 1st offer: the message. The resident validates the module's mailbox copy. */
    assert(answer_poll(0) == 2);
    assert(mb.offers == 1 && BOXP->state == LINK_BOX_OFFERED);
    assert(!memcmp(BOXP->req.text, "hello from the truck", 20) && BOXP->req.msgid_len == 2);
    assert(resident_accept() == LINK_MSG_OK);
    ticks(500);
    assert(out.accepted == 1 && out.e[0].state == POUT_ACCEPTED);
    /* While accepted, the XIAO offers nothing else (one at a time). */
    assert(answer_poll(0) == 1);
    /* RF done (mocked): SENT reaches the outbox. */
    BOXP->state = LINK_BOX_SENT;
    ticks(500);
    assert(out.sent == 1 && out.e[0].state == POUT_FREE);

    /* 2nd: the ack. A corrupted offer is dropped by CRC; the same req_id is re-offered. */
    assert(answer_poll(1) == 2);
    assert(mb.offers == 1 && BOXP->state == LINK_BOX_SENT);
    skew_ms += POUT_REOFFER_MS; now_ms += POUT_REOFFER_MS;
    assert(answer_poll(0) == 2);
    assert(mb.offers == 2 && BOXP->req.kind == LINK_MSG_ACK);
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
    assert(resident_accept() == LINK_MSG_INVALID);     /* the BLN bulletin */
    ticks(500);
    assert(out.rejected == 2);

    /* An offer that misses its poll window is refused by the module. */
    {
        struct pout_entry e = {0};
        uint8_t w[MAX_WIRE], stale[4] = {1, 2, 3, 4};
        e.q.kind = LINK_MSG_TEXT; memcpy(e.q.src_call, "NOCALL", 6); e.q.src_ssid = 7;
        memcpy(e.q.addressee, "W7XYZ    ", 9); e.q.text_len = 2; memcpy(e.q.text, "hi", 2);
        e.req_id = 900; e.state = POUT_QUEUED;
        unsigned inv = mb.offer_invalid;
        inject(w, pout_offer(w, stale, &out, &e, now_ms), ~0u);
        ticks(50);
        assert(mb.offer_invalid == inv + 1 && BOXP->req_id != 900);
    }

    /* Expiry: a request never offered within its lifetime is dropped, not sent late. */
    assert(phone("NOCALL", 7, ":W7XYZ    :too late{55") == PMSG_OK);
    skew_ms += POUT_TTL_MS; now_ms += POUT_TTL_MS;
    assert(!pout_next(&out, now_ms) && out.expired == 1);

    /* Authorization removed: quiet again, no more polls. */
    MST->authorized = 0;
    ticks(2 * STATS_TICKS);
    unsigned p = rx.polls;
    ticks(10 * STATS_TICKS);
    assert(rx.polls == p);

    printf("phone messaging transport passed: %u polls, %u offers, %u results, reasons "
           "ok=%u notmsg=%u rej=%u badid=%u badtext=%u badaddr=%u dup=%u full=%u notdata=%u\n",
           (unsigned)rx.polls, (unsigned)mb.offers, results_seen, (unsigned)out.reasons[PMSG_OK],
           (unsigned)out.reasons[PMSG_NOT_MESSAGE], (unsigned)out.reasons[PMSG_REJ],
           (unsigned)out.reasons[PMSG_BAD_ID], (unsigned)out.reasons[PMSG_BAD_TEXT],
           (unsigned)out.reasons[PMSG_BAD_ADDRESSEE], (unsigned)out.reasons[PMSG_DUP],
           (unsigned)out.reasons[PMSG_FULL], (unsigned)out.reasons[PMSG_NOT_DATA]);
    return 0;
}
