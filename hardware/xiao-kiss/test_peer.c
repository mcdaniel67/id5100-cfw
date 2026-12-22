/* Host test: companion compatibility for MAIN 1.85 startup peer discovery
 * (work/plan185/peer.md). Drives the real link0/link1/link2/link3 module
 * against the real XIAO-side interfaces (link_rx.h, link_reply, remote_in.h,
 * phone_msg.h) and a legacy silent peer. Covers the actual status reply,
 * the quiet fallback, byte-offset contracts, reply windows and cross-version
 * offers. Mechanics beyond compatibility stay in test_link.c / test_msg.c.
 *
 * Build all four configs from the repository root (isolated outputs):
 *   out="$PWD/work/plan185/host"; mkdir -p "$out"
 *   F="-std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined"
 *   cc $F                              hardware/xiao-kiss/test_peer.c -o "$out/peer0"
 *   cc $F -DLINK_DUPLEX                hardware/xiao-kiss/test_peer.c -o "$out/peer1"
 *   cc $F -DLINK_DUPLEX -DLINK_MSG     hardware/xiao-kiss/test_peer.c -o "$out/peer2"
 *   cc $F -DLINK_DUPLEX -DLINK_MSG -DLINK_INPUT \
 *                                      hardware/xiao-kiss/test_peer.c -o "$out/peer3"
 *   "$out/peer0" && "$out/peer1" && "$out/peer2" && "$out/peer3"
 */
#define _DEFAULT_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#define MODULE_HOST_TEST
#include "../../target/modules/aprsrx/afsk.h"
static uint8_t registers[0x90000] __attribute__((aligned(16)));
static uint32_t words[0x90000 / 4];
static struct afsk_frame fake_slots[AFSK_SLOTS];
#include "main/link_rx.h"
#include "main/remote_in.h"
#include "main/phone_msg.h"

static struct parser parser;
static struct link_rx rx;
static unsigned polls_seen, receipts_seen, ax_seen, in_results;
static uint8_t poll_seq[4];
static uint32_t now_ms;
#ifdef LINK_MSG
static struct pout out;
#endif

void host_tx(uint8_t b) {
    unsigned len = feed(&parser, b);
    if (!len)
        return;
    const uint8_t *ax;
    unsigned n;
    switch (link_rx_body(&rx, parser.data, len, &ax, &n)) {
    case LINK_EV_POLL:
        /* Wire contract, body offsets: 09 01 seq[4] (6 bytes, CRC stripped). */
        assert(parser.data[0] == LINK_T_HELLO && parser.data[1] == LINK_POLL && len == 6);
        memcpy(poll_seq, parser.data + 2, 4);
        polls_seen++;
        break;
    case LINK_EV_RECEIPT:
        assert(parser.data[0] == LINK_T_HELLO && parser.data[1] == LINK_RECEIPT && len == 6);
        assert(!memcmp(parser.data + 2, poll_seq, 4));
        receipts_seen++;
        break;
    case LINK_EV_INPUT_RESULT:
        assert(parser.data[0] == LINK_T_INPUT && parser.data[1] == LINK_INPUT_RESULT && len == 5);
        in_results++;
        break;
#ifdef LINK_MSG
    case LINK_EV_MSG_RESULT:
        assert(parser.data[0] == LINK_T_MSG && parser.data[1] == LINK_MSG_RESULT && len == 6);
        pout_result(&out, rx.msg_req_id, rx.msg_state, rx.msg_result, now_ms);
        break;
#endif
    case LINK_EV_AX25:
        ax_seen++;
        break;
    default:
        break;
    }
}
#include "../../target/modules/link0/link0.c"

#define BLOCK (registers + 0xc94)
static void idle_sci(void) {
    words[0x80014 / 4] = 0xffff7f09; /* SCI4 module stopped, as at boot */
    registers[0x88264] = 0x84;       /* TDRE | TEND always (an instant UART) */
}
static void ticks(unsigned n) {
    while (n--) {
        tick();
        now_ms = k.passes * 1000u / 1130u;
    }
}
#ifdef LINK_DUPLEX
static void receiver(uint32_t wr) {
    words[0x1b700 / 4] = 0x41525831;
    registers[0x1b705] = 1;
    words[0x1b724 / 4] = 0x1eb7c;
    words[0x1b728 / 4] = wr;
}
/* bridge.c pacing: status replies 10-11 ms/byte, offers 2.5 ms/byte. */
#define STATUS_GAP 11u
#define OFFER_GAP 3u
/* XIAO -> MAIN: one byte per foreground read, optional single-byte corruption. */
static void xsend(const uint8_t *w, unsigned n, unsigned gap, unsigned flip) {
    for (unsigned j = 0; j < n; j++) {
        R(0x88265) = w[j] ^ (j == flip ? 0x01 : 0);
        SSR = 0xc4;
        ticks(1);
        SSR = 0x84;
        ticks(gap);
    }
}
static int wait_poll(unsigned limit) {
    unsigned before = polls_seen;
    for (unsigned i = 0; i < limit && polls_seen == before; i++)
        ticks(1);
    return polls_seen != before;
}
/* The actual bridge.c status reply: link_reply() over the live challenge. */
static void reply_now(int subscribed, unsigned flip) {
    uint8_t w[MAX_WIRE];
    xsend(w, link_reply(w, &rx, subscribed), STATUS_GAP, flip);
}
/* Decode one encoded frame back to its body (for byte-contract checks). */
static unsigned decode_body(uint8_t *body, const uint8_t *w, unsigned n) {
    struct parser q = {0};
    unsigned len = 0;
    for (unsigned i = 0; i < n; i++) {
        unsigned l = feed(&q, w[i]);
        if (l) {
            len = l;
            memcpy(body, q.data, l);
        }
    }
    return len;
}
#endif

#ifdef LINK_DUPLEX
/* Port state a front-panel power-off left behind must not lock the link out.
 * Runs in children, so each case starts with an untouched module. */
static void leftover(unsigned c) {
    if (c == 0) {                                       /* seen on the radio */
        R(0x8c060) |= 0x20; SCR = 0x30;
#ifdef LINK_FAST
    } else if (c == 1) {                                /* off while at 153,600 */
        R(0x8c060) |= 0x20; SCR = 0x70; R(IER1D) |= 1; R(ISELR232) = 1;
#ifdef LINK_APPS
        R(IER1C) |= 0x80; R(ISELR231) = 1;
#endif
#endif
    } else if (c == 2) {                                /* restart under a running link */
        link_mode = PROBE; assert(wait_poll(2000));
        assert(k.on && k.owned);
        polls_seen = 0; MSTP |= STOP;
        ticks(2); assert(!k.on && SCR);
    } else if (c == 3) {                                /* a real owner: clock running */
        MSTP &= ~STOP; SCR = 0x30; R(0x8c060) |= 0x20;
    } else if (c == 4) {                                /* a real owner: pin driven */
        R(0x8c000) |= 0x20; R(0x8c060) |= 0x20;
    }
    link_mode = PROBE;
    if (c >= 3) {
        ticks(3000);
        assert(!polls_seen && !k.on && k.wire_lost && (R(0x8c060) & 0x20));
        if (c == 3) assert(SCR == 0x30 && !(MSTP & STOP));
        return;
    }
    assert(wait_poll(2000) && !k.wire_lost == (c != 2));
    ticks(20); reply_now(1, ~0u); ticks(500);
    assert(peer.accepted == 1);
}
static void leftovers(void) {
    for (unsigned c = 0; c < 5; c++) {
        int status;
        pid_t child = fork();
        assert(child >= 0);
        if (!child) { leftover(c); _exit(0); }
        assert(waitpid(child, &status, 0) == child && !status);
    }
}
#endif

int main(void) {
    srand(5100);
    idle_sci();
    memset(SHADOW, 0x5a, LINK_BLOCK); /* garbage, as after a cold load */
    for (unsigned i = 0; i < LINK_BLOCK; i++)
        BLOCK[i] = (uint8_t)rand();

#ifndef LINK_DUPLEX
    /* --- link0 (v0): a legacy MAIN-side companion, outbound only ------------- */
    ticks(40000);
    assert(rx.complete && !memcmp(rx.published, BLOCK, LINK_BLOCK));
    assert(rx.stats_seen && !rx.bad);
    /* No HELLO poll ever, and the receiver is never enabled: a legacy module
     * offers no active discovery hook and cannot hear any reply. */
    assert(!rx.polls && !receipts_seen && !(SCR & 0x10));
    /* The original untyped kissrx stream still decodes on the same peer. */
    {
        uint8_t f[MAX_AX], w[MAX_WIRE];
        for (unsigned i = 0; i < 40; i++)
            f[i] = (uint8_t)(0x82 + i);
        unsigned n = encode(w, f, 40, 0);
        for (unsigned i = 0; i < n; i++)
            host_tx(w[i]);
        assert(rx.untyped == 1 && ax_seen >= 1);
    }
    printf("peer0 (link0 v0) passed: %u commits, %u stats, no polls, RE off\n",
           (unsigned)rx.commits, (unsigned)rx.stats_seen);
    return 0;
#else
    leftovers();
    /* --- A. Boot is quiet: nothing to discover passively --------------------- */
    ticks(20000);
    assert(!polls_seen && !k.on && !rx.runs && (MSTP & STOP) && !(R(0x8c060) & 0x20));

    /* --- B. Probe: the actual status reply earns exactly one receipt --------- */
    uint32_t t0 = k.passes;
    link_mode = PROBE;
    assert(wait_poll(2000));
    assert(link_mode == QUIET);                         /* the probe is consumed once */
    assert(!memcmp(poll_seq, peer.seq, 4));
    assert(link_be32(poll_seq) == peer.last);           /* seq is the poll pass count */
    {   /* Reply wire contract: 09 02 seq[4] subscribed (7 bytes). */
        uint8_t w[MAX_WIRE], body[16];
        unsigned n = link_reply(w, &rx, 1);
        assert(decode_body(body, w, n) == 7);
        assert(body[0] == LINK_T_HELLO && body[1] == LINK_REPLY);
        assert(!memcmp(body + 2, poll_seq, 4) && body[6] == 1);
    }
    reply_now(1, ~0u);
    unsigned i;
    for (i = 0; i < 500 && !receipts_seen; i++)
        ticks(1);
    assert(receipts_seen == 1 && peer.accepted == 1 && peer.phone == 1 && !rx.waiting);
    unsigned roundtrip = k.passes - t0;
    assert(roundtrip < 1000);                           /* inside the reply window */

    /* --- C. A duplicate reply is invalid, never a second receipt ------------- */
    reply_now(1, ~0u);
    ticks(200);
    assert(peer.accepted == 1 && peer.invalid == 1 && receipts_seen == 1);

    /* --- D. Late reply: past 1000 passes it is refused; idle clears pending -- */
    link_mode = PROBE;
    assert(wait_poll(2000));
    ticks(1001);
    {
        uint8_t w[MAX_WIRE];
        xsend(w, link_reply(w, &rx, 1), 1, ~0u);        /* any pace: still too late */
    }
    assert(peer.accepted == 1 && peer.invalid == 2 && peer.pending);
    ticks(2000);                                        /* quiet idle -> SCI4 off */
    assert(!k.on && !peer.pending && !(R(0x8c060) & 0x20));

    /* --- E/F/G. One poll survives garbage; only a valid reply is accepted ---- */
    link_mode = PROBE;
    assert(wait_poll(2000));
    reply_now(1, 2);                                    /* CRC broken: dropped, not counted */
    ticks(50);
    assert(peer.accepted == 1 && peer.invalid == 2 && rx.waiting && peer.pending);
    {   /* Subscription flag out of range (2): decoded but refused. */
        uint8_t b[6] = {LINK_REPLY, poll_seq[0], poll_seq[1], poll_seq[2], poll_seq[3], 2};
        uint8_t w[MAX_WIRE];
        xsend(w, encode_typed(w, LINK_T_HELLO, b, sizeof b, 0, 0), STATUS_GAP, ~0u);
    }
    ticks(50);
    assert(peer.accepted == 1 && peer.invalid == 3 && peer.pending);
    reply_now(0, ~0u);                                  /* the real reply, phone gone */
    ticks(200);
    assert(peer.accepted == 2 && peer.phone == 0 && receipts_seen == 2);

    /* --- H. UART error mid-reply resets the parser; the next poll recovers --- */
    link_mode = PROBE;
    assert(wait_poll(2000));
    {
        uint8_t w[MAX_WIRE];
        unsigned n = link_reply(w, &rx, 1);
        xsend(w, n / 2, STATUS_GAP, ~0u);
        SSR = 0x84 | 0x38;                              /* ORER | FER | PER */
        ticks(1);
        SSR = 0x84;
        assert(!(SSR & 0x38) && peer.errors == 1 && peer.accepted == 2);
        xsend(w + n / 2, n - n / 2, STATUS_GAP, ~0u);   /* tail without END: ignored */
    }
    ticks(50);
    assert(peer.accepted == 2);
    link_mode = PROBE;
    assert(wait_poll(2000));
    reply_now(1, ~0u);
    ticks(200);
    assert(peer.accepted == 3 && receipts_seen == 3);

#if !defined(LINK_MSG) && !defined(LINK_INPUT)
    /* --- I. link1 vs newer peers: msg/input offers are invalid, harmless ----- */
    {
        struct rin rinstate = {0};
        struct pout o = {0};
        struct pout_entry *e;
        uint8_t f[64], w[MAX_WIRE];
        unsigned n = 0;                                 /* minimal UI frame for pout */
        const char *dst = "APDR17", *src = "NOCALL";
        for (unsigned j = 0; j < 6; j++) f[n++] = (uint8_t)((j < 6 ? dst[j] : ' ') << 1);
        f[n++] = 0xe0;
        for (unsigned j = 0; j < 6; j++) f[n++] = (uint8_t)((j < 6 ? src[j] : ' ') << 1);
        f[n++] = 0x61 | 7 << 1 /* last address */;
        f[n++] = 0x03; f[n++] = 0xf0;
        memcpy(f + n, ":W7XYZ    :hi{1", 15); n += 15;
        assert(pout_add_frame(&o, f, n, now_ms) == PMSG_OK);

        link_mode = PROBE;
        assert(wait_poll(2000));
        e = pout_next(&o, now_ms);
        assert(e);
        xsend(w, pout_offer(w, poll_seq, &o, e, now_ms), OFFER_GAP, ~0u);
        ticks(50);
        assert(peer.invalid == 4 && peer.accepted == 3);

        link_mode = PROBE;
        assert(wait_poll(2000));
        rin_key(&rinstate, 0x04, now_ms);
        xsend(w, rin_offer(w, poll_seq, &rinstate, now_ms), OFFER_GAP, ~0u);
        ticks(50);
        assert(peer.invalid == 5 && !registers[0x12046] && !registers[0x12047]);

        link_mode = PROBE;                              /* status still works after both */
        assert(wait_poll(2000));
        reply_now(1, ~0u);
        ticks(200);
        assert(peer.accepted == 4 && receipts_seen == 4);
    }
#endif

    /* --- J. Legacy silent peer in mirror mode: polls go unanswered ----------- */
    link_mode = MIRROR;
    unsigned polls0 = rx.polls, invalid0 = peer.invalid, accepted0 = peer.accepted;
    ticks(4 * STATS_TICKS);
    assert(rx.polls >= polls0 + 3);                     /* polling continues, ~2 s */
    assert(peer.accepted == accepted0 && peer.invalid == invalid0); /* silence != invalid */
    assert(rx.complete && !memcmp(rx.published, BLOCK, LINK_BLOCK));
    assert(rx.stats_seen && !rx.bad);
    receiver(0);
    ticks(2000);
    fake_slots[0].seq = 0;
    fake_slots[0].len = 40;
    for (unsigned j = 0; j < 40; j++)
        fake_slots[0].data[j] = (uint8_t)(0x82 + j);
    receiver(1);
    unsigned ax0 = ax_seen;
    ticks(2000);
    assert(ax_seen == ax0 + 1);                         /* APRS flows without any reply */
    {
        uint8_t w[MAX_WIRE];
        unsigned n = encode(w, fake_slots[0].data, 40, 0);
        for (unsigned j = 0; j < n; j++)
            host_tx(w[j]);
        assert(rx.untyped == 1);                        /* legacy untyped stream decodes */
    }
    link_mode = QUIET;
    ticks(2000);
    assert(!k.on && !SCR && !(R(0x8c060) & 0x20));

    /* --- K. SCI4 contention at startup: the probe is consumed anyway --------- */
    registers[0x8c000] |= 0x20;                         /* another owner holds the mux */
    polls0 = rx.polls;
    unsigned lost0 = k.wire_lost;
    link_mode = PROBE;
    ticks(500);
    assert(link_mode == QUIET && rx.polls == polls0 && k.wire_lost > lost0 && !k.on);
    registers[0x8c000] &= ~0x20u;

#ifdef LINK_MSG
    /* --- L. link2/link3: an actual phone offer lands in the mailbox ---------- */
    {
        struct link_msg_state *mst = (struct link_msg_state *)&registers[LINK_MSG_STATE_ADDR];
        struct link_msg_box *box = (struct link_msg_box *)&registers[LINK_MSG_BOX_ADDR];
        uint8_t f[64], w[MAX_WIRE];
        unsigned n = 0;
        const char *dst = "APDR17", *src = "NOCALL";
        for (unsigned j = 0; j < 6; j++) f[n++] = (uint8_t)((j < 6 ? dst[j] : ' ') << 1);
        f[n++] = 0xe0;
        for (unsigned j = 0; j < 6; j++) f[n++] = (uint8_t)((j < 6 ? src[j] : ' ') << 1);
        f[n++] = 0x61 | 7 << 1 /* last address */;
        f[n++] = 0x03; f[n++] = 0xf0;
        memcpy(f + n, ":W7XYZ    :hello{7", 18); n += 18;
        assert(pout_add_frame(&out, f, n, now_ms) == PMSG_OK);

        mst->magic = LINK_MSG_STATE_MAGIC;              /* 'M' over the debug cable */
        mst->authorized = 1;
        assert(wait_poll(4 * STATS_TICKS));             /* quiet link2 polls only now */
        struct pout_entry *e = pout_next(&out, now_ms);
        assert(e);
        xsend(w, pout_offer(w, poll_seq, &out, e, now_ms), OFFER_GAP, ~0u);
        ticks(200);
        assert(mb.offers == 1 && box->magic == LINK_MSG_BOX_MAGIC);
        assert(box->state == LINK_BOX_OFFERED && box->crc == req_crc(&box->req));
        assert(box->req.text_len == 5 && !memcmp(box->req.text, "hello", 5));
        assert(peer.phone == 1 && peer.accepted == accepted0 + 1); /* offer counts as the reply */
        box->state = LINK_BOX_SENT;                     /* resident verdict (mocked) */
        ticks(500);
        assert(out.sent == 1);

#ifndef LINK_INPUT
        /* link2 vs a link3 peer: an input offer is invalid, never touches RAM. */
        {
            struct rin rinstate = {0};
            assert(wait_poll(4 * STATS_TICKS));
            rin_key(&rinstate, 0x04, now_ms);
            unsigned inv = peer.invalid;
            xsend(w, rin_offer(w, poll_seq, &rinstate, now_ms), OFFER_GAP, ~0u);
            ticks(50);
            assert(peer.invalid == inv + 1 && !registers[0x12046] && !registers[0x12047]);
        }
#endif
    }
#endif

#ifdef LINK_INPUT
    /* --- M. link3: the actual remote-input offer and its RESULT -------------- */
    {
        struct rin rinstate = {0};
        uint8_t w[MAX_WIRE];
        assert(wait_poll(4 * STATS_TICKS));
        rin_key(&rinstate, 0x04, now_ms);               /* QUICK, not yet authorized */
        xsend(w, rin_offer(w, poll_seq, &rinstate, now_ms), OFFER_GAP, ~0u);
        ticks(200);
        assert(in_results == 1 && rx.in_result == LINK_IN_UNAUTHORIZED);
        rin_result(&rinstate, rx.in_id, rx.in_result);
        assert(rinstate.unauthorized == 1 && !registers[0x12046] && !registers[0x12047]);

        remote_grant = 40000;                           /* remote-auth, ~35 s of passes */
        ticks(1);
        assert(wait_poll(4 * STATS_TICKS));             /* remote on: ~0.5 s polls */
        rin_key(&rinstate, 0x01, now_ms);               /* MENU */
        xsend(w, rin_offer(w, poll_seq, &rinstate, now_ms), OFFER_GAP, ~0u);
        for (unsigned j = 0; j < 150 && in_results < 2; j++)
            ticks(1);                                   /* RESULT before the 150 ms release */
        assert(in_results == 2 && rx.in_result == LINK_IN_APPLIED);
        assert(registers[0x12046] == 0x1d && registers[0x12047] == 0x01);
        rin_result(&rinstate, rx.in_id, rx.in_result);
        assert(rinstate.applied == 1 && rinstate.state == RIN_EMPTY);
        ticks(300);                                     /* 150 ms hold, then release */
        assert(!registers[0x12046] && !registers[0x12047]);

        assert(wait_poll(4 * STATS_TICKS));             /* status replies coexist */
        reply_now(1, ~0u);
        ticks(200);
        assert(peer.phone == 1 && receipts_seen);

        remote_grant = 1;                               /* authorization expires */
        ticks(5);
    }
#endif

#ifdef LINK_MSG
    /* --- N. Authorization gone: quiet fallback, SCI4 released ---------------- */
    {
        struct link_msg_state *mst = (struct link_msg_state *)&registers[LINK_MSG_STATE_ADDR];
        mst->authorized = 0;
        link_mode = QUIET;
        ticks(2 * STATS_TICKS);
        polls0 = rx.polls;
        ticks(10 * STATS_TICKS);
        assert(rx.polls == polls0 && !k.on);
    }
#endif
    printf("peer%d passed: %u polls, %u receipts, %u accepted, %u invalid, %u errors, "
           "probe roundtrip %u passes\n",
#if defined(LINK_INPUT)
           3,
#elif defined(LINK_MSG)
           2,
#else
           1,
#endif
           (unsigned)rx.polls, receipts_seen, (unsigned)peer.accepted,
           (unsigned)peer.invalid, (unsigned)peer.errors, roundtrip);
    return 0;
#endif
}