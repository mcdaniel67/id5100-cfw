#pragma once
#include <stdint.h>

/* One fixed rate, set the same on both ends. Exact at PCLK 49.152 MHz for
 * 9600, 19200, 38400, 76800 and 153600; use a lower one for long wiring. */
#ifndef LINK_BAUD
#define LINK_BAUD 153600u
#endif
#define LINK_BRR (49152000u / 32u / LINK_BAUD - 1u)

/* SCI4 link v0 (notes/LINK.md). Each SLIP frame carries a body and a fresh
 * CRC-16/X-25 over the body, low byte first, as
 * [type][payload]. Only the phone-facing interface carries KISS (port zero, no FCS). */
enum { MAX_AX = 328, END = 0xc0, ESC = 0xdb, MAX_WIRE = 2 * (MAX_AX + 3) + 2 };
enum {
    LINK_T_AX25 = 0x01,   /* AX.25 frame, no FCS */
    LINK_T_RUN = 0x02,    /* display run: gen, offset u16 BE, 1..LINK_RUN_MAX bytes */
    LINK_T_COMMIT = 0x03, /* display commit: gen. Runs since the last commit form one update */
    LINK_T_STATS = 0x04,  /* struct link_stats, big-endian */
    /* Radio state M->X, ~5 Hz while remote control is on (notes/LINK.md "Radio API"):
     * type, version, screen class, flags, then for A and B: Hz u32 BE, mode byte,
     * busy, signal ADC u16 BE, name 16 B, memory label 6 B, memory number u16 BE. */
    LINK_T_STATE = 0x05,
    LINK_STATE_V = 2, LINK_STATE_SCREEN = 2, LINK_STATE_FLAGS = 3, LINK_STATE_SIDES = 4,
    LINK_STATE_SIDE_LEN = 32, LINK_STATE_LEN = LINK_STATE_SIDES + 2 * LINK_STATE_SIDE_LEN,
    LINK_STATE_MAIN_B = 1, LINK_STATE_TX = 2, LINK_STATE_APRS = 4, LINK_STATE_APRS_B = 8,
    LINK_STATE_ARMED = 16,
    LINK_STATE_EDIT_SURE = 32, /* this MAIN has LINK_IN_UNVERIFIED: a refused store or clear wrote nothing */
    /* Version 3 appends to version 2: for A and B, bytes 4-14 of the stock working
     * record (11 B), monitor 0/1, memory skip 0/1/2 (off, skip, PSKIP); then TX
     * power for VHF and for UHF (0 low, 1 mid, 2 high), scanning (bit 0 A, bit 1 B), and what
     * covers Home: 1 a pop-up, 2 an entry screen (power, GPS). */
    LINK_STATE_V3 = 3, LINK_STATE_EXT_SIDE_LEN = 13,
    LINK_STATE_POWER = LINK_STATE_LEN + 2 * LINK_STATE_EXT_SIDE_LEN,
    LINK_STATE_SCAN = LINK_STATE_POWER + 2, LINK_STATE_OVERLAY = LINK_STATE_SCAN + 1,
    LINK_STATE3_LEN = LINK_STATE_OVERLAY + 1,
    /* Version 4 appends to version 3, for A and B: DTCS code index, volume and
     * squelch in stock's steps, 0-32. */
    LINK_STATE_V4 = 4, LINK_STATE_LEVELS = LINK_STATE3_LEN, LINK_STATE_LEVELS_SIDE_LEN = 3,
    LINK_STATE4_LEN = LINK_STATE_LEVELS + 2 * LINK_STATE_LEVELS_SIDE_LEN,
    LINK_T_HELLO = 0x09, /* kind, sequence u32 BE, optional BLE subscription */
    LINK_POLL = 1, LINK_REPLY = 2, LINK_RECEIPT = 3,
    /* Phone KISS TNC (notes/LINK.md "Phone KISS TNC"):
     * OFFER X->M: kind, poll seq u32, req_id u16 BE, then the AX.25 frame, no FCS.
     * RESULT M->X: kind, req_id u16 BE, box state, result. Kind 1 was the
     * structured message offer. */
    LINK_T_MSG = 0x0A,
    LINK_MSG_RESULT = 2, LINK_MSG_OFFER = 3,
    LINK_MSG_OFFER_FIXED = 8, LINK_MSG_RESULT_LEN = 6,
    /* Remote head input (notes/LINK.md "Remote head input"):
     * OFFER X->M: kind, poll seq u32, id u16 BE, class, code, hold ms u16 BE (12 B).
     * RESULT M->X: kind, id u16 BE, result (5 B). The two event bytes are what the
     * real head writes at MAIN 0x12046 (decoded by the head firmware itself). */
    LINK_T_INPUT = 0x0B,
    LINK_INPUT_OFFER = 1, LINK_INPUT_RESULT = 2,
    LINK_INPUT_OFFER_LEN = 12, LINK_INPUT_RESULT_LEN = 5,
    /* Class 0x40 + side: turn that side's knob by the signed code. */
    LINK_IN_DIAL = 0x40, LINK_DIAL_MAX = 20,
    /* SET X->M: kind, poll seq u32, id u16 BE, what, side, value u32 BE
     * (target/radio_set.h). The RESULT follows when MAIN has done it. */
    LINK_INPUT_SET = 3, LINK_INPUT_SET_LEN = 14,
    LINK_IN_APPLIED = 0, LINK_IN_UNAUTHORIZED = 1, LINK_IN_BUSY = 2, LINK_IN_REFUSED = 3,
    LINK_IN_UNVERIFIED = 7, /* target/radio_set.h: a memory was written, but is not what was asked */
    /* 0x0C was the retired baud step-up offer. */
    /* XIAO identity for MENU > Modchip (rx7, notes/LINK.md "Modchip menu"):
     * REQUEST M->X: kind, seq u32 (6 B incl. type), in place of a poll.
     * REPLY X->M: kind, the same seq, IPv4 address (0.0.0.0 = not joined),
     * build id 8 B NUL padded (18 B). An older XIAO counts the request as bad
     * and does not answer; MAIN then shows no identity. */
    LINK_T_INFO = 0x0D,
    LINK_INFO_REQUEST = 1, LINK_INFO_REPLY = 2,
    LINK_INFO_REQUEST_LEN = 6, LINK_INFO_REPLY_LEN = 18,
    LINK_T_MEMORIES = 0x0E, /* M->X: one programmed memory (target/radio_set.h) */
    LINK_T_SETTINGS = 0x0F, /* M->X: 12 menu settings (target/radio_set.h) */
    LINK_T_RECORD = 0x10,   /* M->X: one memory whole (target/radio_set.h) */
    /* M->X: a piece of an AIS burst (target/ais_tap.h): id u16, piece 0-4, side, ring start u16, signal u16,
     * then 256 samples. */
    LINK_T_BURST = 0x11, LINK_BURST_HEAD = 9,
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
