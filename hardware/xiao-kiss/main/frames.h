#pragma once
#include <stdint.h>

/* SCI4 link v0 (notes/LINK.md). Each SLIP frame carries a body and a fresh
 * CRC-16/X-25 over the body, low byte first. A body whose first byte is below
 * 0x10 is typed: [type][payload]. Anything else is a bare AX.25 frame (an
 * AX.25 address byte is an ASCII character shifted left, so it is >= 0x60);
 * that keeps the original kissrx stream valid. Only the phone-facing
 * interface carries KISS (port zero, no FCS). */
enum { MAX_AX = 328, END = 0xc0, ESC = 0xdb, MAX_WIRE = 2 * (MAX_AX + 3) + 2 };
enum {
    LINK_T_AX25 = 0x01,   /* AX.25 frame, no FCS */
    LINK_T_RUN = 0x02,    /* display run: gen, offset u16 BE, 1..LINK_RUN_MAX bytes */
    LINK_T_COMMIT = 0x03, /* display commit: gen. Runs since the last commit form one update */
    LINK_T_STATS = 0x04,  /* struct link_stats, big-endian */
    LINK_T_HELLO = 0x09, /* kind, sequence u32 BE, optional BLE subscription */
    LINK_POLL = 1, LINK_REPLY = 2, LINK_RECEIPT = 3,
    /* Phone messaging (LINK_MSG builds, notes/LINK.md "Phone messaging"):
     * OFFER X->M: kind, poll seq u32, req_id u16 BE, then struct link_msg_req
     *   fields in order (kind, ssid, call[6], addressee[9], msgid_len, msgid[5],
     *   text_len, text[text_len]) - LINK_MSG_OFFER_FIXED + text_len bytes.
     * RESULT M->X: kind, req_id u16 BE, box state, result. */
    LINK_T_MSG = 0x0A,
    LINK_MSG_OFFER = 1, LINK_MSG_RESULT = 2,
    LINK_MSG_OFFER_FIXED = 32, LINK_MSG_RESULT_LEN = 6,
    /* Remote head input (LINK_INPUT builds, notes/LINK.md "Remote head input"):
     * OFFER X->M: kind, poll seq u32, id u16 BE, class, code, hold ms u16 BE (12 B).
     * RESULT M->X: kind, id u16 BE, result (5 B). The two event bytes are what the
     * real head writes at MAIN 0x12046 (decoded by the head firmware itself). */
    LINK_T_INPUT = 0x0B,
    LINK_INPUT_OFFER = 1, LINK_INPUT_RESULT = 2,
    LINK_INPUT_OFFER_LEN = 12, LINK_INPUT_RESULT_LEN = 5,
    LINK_IN_APPLIED = 0, LINK_IN_UNAUTHORIZED = 1, LINK_IN_BUSY = 2, LINK_IN_REFUSED = 3,
    /* Baud step-up (link4, notes/LINK.md "link4"), always offered at 9600:
     * OFFER M->X: kind, seq u32, BRR (7 B incl. type), in place of a poll.
     * ACCEPT X->M: kind, the same seq, the same BRR. The XIAO switches after its
     * ACCEPT has left; MAIN after it parsed it. Either side falls back to 9600
     * on its own when it stops hearing valid traffic. */
    LINK_T_CAPS = 0x0C,
    LINK_CAPS_OFFER = 1, LINK_CAPS_ACCEPT = 2, LINK_CAPS_LEN = 7,
    LINK_BRR_SLOW = 159, LINK_BRR_FAST = 9, /* 9600 / 153,600 at PCLK 49.152 MHz */
    /* The same rate, offered by a MAIN that buffers reception: app replies then
     * arrive as unpaced bursts. A XIAO without burst support refuses this value
     * and stays at 9600, so it is never asked for app data at a speed it ignores. */
    LINK_CAPS_BURST = 0x80 | LINK_BRR_FAST,
    /* XIAO identity for MENU > Modchip (rx7, notes/LINK.md "Modchip menu"):
     * REQUEST M->X: kind, seq u32 (6 B incl. type), in place of a poll.
     * REPLY X->M: kind, the same seq, IPv4 address (0.0.0.0 = not joined),
     * build id 8 B NUL padded (18 B). An older XIAO counts the request as bad
     * and does not answer; MAIN then shows no identity. */
    LINK_T_INFO = 0x0D,
    LINK_INFO_REQUEST = 1, LINK_INFO_REPLY = 2,
    LINK_INFO_REQUEST_LEN = 6, LINK_INFO_REPLY_LEN = 18,
    LINK_TYPED_MAX = 0x10,
    LINK_RUN_MAX = 48,
    LINK_BLOCK = 0x444, /* MAIN display block mirrored at RAM 0xC94 */
};
_Static_assert(LINK_INFO_REPLY == LINK_REPLY, "rx7 accepts an identity reply through its HELLO path");
struct link_stats {     /* all fields big-endian on the wire */
    uint8_t version;    /* 0 */
    uint8_t flags;      /* bit0: SCI4 currently enabled */
    uint8_t ax_lost[4], ax_sent[4], runs[4], commits[4], refreshes[4], wire_lost[4];
};
static inline uint16_t update_crc(uint16_t crc, uint8_t b) {
    crc ^= b;
    for (unsigned i = 0; i < 8; i++)
        crc = (crc >> 1) ^ ((crc & 1) ? 0x8408 : 0);
    return crc;
}
static inline unsigned stuff(uint8_t *out, unsigned n, uint8_t b) {
    if (b == END || b == ESC) {
        out[n++] = ESC;
        b = b == END ? 0xdc : 0xdd;
    }
    out[n++] = b;
    return n;
}
static inline unsigned encode(uint8_t *out, const volatile uint8_t *data, unsigned len, int kiss) {
    if (len < 16 || len > MAX_AX)
        return 0;
    unsigned n = 0;
    uint16_t crc = 0xffff;
    out[n++] = END;
    if (kiss)
        out[n++] = 0;
    for (unsigned i = 0; i < len; i++) {
        uint8_t b = data[i];
        if (!kiss)
            crc = update_crc(crc, b);
        n = stuff(out, n, b);
    }
    if (!kiss) {
        crc ^= 0xffff;
        n = stuff(out, n, (uint8_t)crc);
        n = stuff(out, n, crc >> 8);
    }
    out[n++] = END;
    return n;
}
/* Typed link frame: END [type][hdr][data] crc_lo crc_hi END. */
static inline unsigned encode_typed(uint8_t *out, uint8_t type, const uint8_t *hdr, unsigned hn,
                                    const volatile uint8_t *data, unsigned len) {
    unsigned n = 0;
    uint16_t crc = update_crc(0xffff, type);
    out[n++] = END;
    n = stuff(out, n, type);
    for (unsigned i = 0; i < hn; i++) {
        crc = update_crc(crc, hdr[i]);
        n = stuff(out, n, hdr[i]);
    }
    for (unsigned i = 0; i < len; i++) {
        uint8_t b = data[i];
        crc = update_crc(crc, b);
        n = stuff(out, n, b);
    }
    crc ^= 0xffff;
    n = stuff(out, n, (uint8_t)crc);
    n = stuff(out, n, crc >> 8);
    out[n++] = END;
    return n;
}
#ifndef PARSER_MAX
#define PARSER_MAX (MAX_AX + 3)
#endif
struct parser {
    unsigned n, active, escape;
    uint16_t crc;
    uint8_t data[PARSER_MAX];
};
static inline unsigned feed(struct parser *p, uint8_t b) {
    if (b == END) {
        unsigned len = p->active && !p->escape && p->n >= 3 && p->crc == 0xf0b8 ? p->n - 2 : 0;
        p->active = 1;
        p->n = p->escape = 0;
        p->crc = 0xffff;
        return len;
    }
    if (!p->active)
        return 0;
    if (p->escape) {
        p->escape = 0;
        if (b == 0xdc)
            b = END;
        else if (b == 0xdd)
            b = ESC;
        else {
            p->active = 0;
            return 0;
        }
    } else if (b == ESC) {
        p->escape = 1;
        return 0;
    }
    if (p->n >= sizeof p->data) {
        p->active = 0;
        return 0;
    }
    p->data[p->n++] = b;
    p->crc = update_crc(p->crc, b);
    return 0;
}
