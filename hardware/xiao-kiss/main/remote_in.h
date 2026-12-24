#pragma once
/* Remote head input on the XIAO (notes/LINK.md "Remote head input"). Pure C,
 * shared by web.c/bridge.c and the host test.
 *
 * A web tap (x, y on the 320x128 head screen) waits here until the renderer
 * (tools/headsim/live.py) decodes it with the real head firmware against the
 * screen currently shown, then it is offered to link3 on its next poll. Hard
 * keys skip decoding. One input at a time; a stale input is dropped, never
 * applied late. link3 enforces authorization, the key whitelist and timing. */
#include <stdint.h>
#include "frames.h"

#define RIN_TTL_MS 3000u        /* tap to radio: older input is dropped */
#define RIN_REOFFER_MS 1200u    /* no RESULT: offer the same id again */
#define RIN_HOLD_MS 150u
#define RIN_KEY_GAP_MS 300u     /* key to key: the hold, then long enough for stock to see it released */

enum { RIN_EMPTY, RIN_DECODE, RIN_READY, RIN_OFFERED };
struct rin {
    uint8_t state, cls, code, last_result;
    uint8_t set;                /* 1: cls/code/value are a SET request (what, side, value) */
    uint32_t value;
    uint16_t id, x, y, last_id;
    uint32_t at_ms, offered_ms, key_ms; /* key_ms: when the last key press went out */
    uint8_t key_down;                   /* key_ms is worth looking at */
    uint32_t taps, keys, no_target, applied, unauthorized, busy, refused, expired;
};

static inline void rin_expire(struct rin *r, uint32_t now) {
    if (r->state != RIN_EMPTY && now - r->at_ms >= RIN_TTL_MS) { r->state = RIN_EMPTY; r->expired++; }
}
/* A new tap replaces anything not yet applied: the newest intent wins. */
static inline uint16_t rin_tap(struct rin *r, uint16_t x, uint16_t y, uint32_t now) {
    if (++r->id == 0) ++r->id;
    r->set = 0;
    r->x = x < 320 ? x : 319;
    r->y = y < 128 ? y : 127;
    r->state = RIN_DECODE;
    r->at_ms = now;
    r->taps++;
    return r->id;
}
static inline int rin_decoded(struct rin *r, uint16_t id, uint8_t cls, uint8_t code, uint32_t now) {
    rin_expire(r, now);
    if (r->state != RIN_DECODE || id != r->id) return 0;
    if (!cls || !code) { r->state = RIN_EMPTY; r->no_target++; return 1; } /* tap hit nothing */
    r->cls = cls;
    r->code = code;
    r->state = RIN_READY;
    return 1;
}
/* Hard keys arrive as [current screen class, key]: MENU 01, HOME 02, DR 03,
 * QUICK 04 (live captures on screens 03 and 06). The caller supplies the class
 * of the screen being shown; rin_key keeps the screen-1D form for older tests. */
static inline uint16_t rin_key_on(struct rin *r, uint8_t cls, uint8_t code, uint32_t now) {
    if (++r->id == 0) ++r->id;
    r->set = 0;
    r->cls = cls;
    r->code = code;
    r->state = RIN_READY;
    r->at_ms = now;
    r->keys++;
    return r->id;
}
static inline uint16_t rin_set(struct rin *r, uint8_t what, uint8_t side, uint32_t value, uint32_t now) {
    uint16_t id = rin_key_on(r, what, side, now);
    r->set = 1;
    r->value = value;
    return id;
}
static inline uint16_t rin_key(struct rin *r, uint8_t code, uint32_t now) { return rin_key_on(r, 0x1d, code, now); }
/* A press sent while the last one is still held is lost: link3 says busy, or stock
 * sees one long press. A re-offer is the same press, and settings and dials hold nothing. */
static inline int rin_is_key(const struct rin *r) { return !r->set && (r->cls & 0xfe) != LINK_IN_DIAL; }
static inline int rin_offerable(struct rin *r, uint32_t now) {
    rin_expire(r, now);
    if (r->key_down && now - r->key_ms >= RIN_KEY_GAP_MS) r->key_down = 0;
    if (r->state == RIN_READY && r->key_down && rin_is_key(r)) return 0;
    return r->state == RIN_READY || (r->state == RIN_OFFERED && now - r->offered_ms >= RIN_REOFFER_MS);
}
static inline unsigned rin_offer(uint8_t *wire, const uint8_t seq[4], struct rin *r, uint32_t now) {
    uint8_t b[LINK_INPUT_OFFER_LEN - 1] = {LINK_INPUT_OFFER, seq[0], seq[1], seq[2], seq[3],
        (uint8_t)(r->id >> 8), (uint8_t)r->id, r->cls, r->code, RIN_HOLD_MS >> 8, RIN_HOLD_MS & 255};
    r->state = RIN_OFFERED;
    r->offered_ms = now;
    if (rin_is_key(r)) { r->key_ms = now; r->key_down = 1; }
    if (r->set) {
        uint8_t s[LINK_INPUT_SET_LEN - 1] = {LINK_INPUT_SET, seq[0], seq[1], seq[2], seq[3],
            (uint8_t)(r->id >> 8), (uint8_t)r->id, r->cls, r->code, (uint8_t)(r->value >> 24),
            (uint8_t)(r->value >> 16), (uint8_t)(r->value >> 8), (uint8_t)r->value};
        return encode_typed(wire, LINK_T_INPUT, s, sizeof s, 0, 0);
    }
    return encode_typed(wire, LINK_T_INPUT, b, sizeof b, 0, 0);
}
static inline void rin_result(struct rin *r, uint16_t id, uint8_t result) {
    r->last_id = id;
    r->last_result = result;
    if (result == LINK_IN_APPLIED) r->applied++;
    else if (result == LINK_IN_UNAUTHORIZED) r->unauthorized++;
    else if (result == LINK_IN_BUSY) r->busy++;
    else r->refused++;
    if (id == r->id && r->state == RIN_OFFERED) r->state = RIN_EMPTY; /* busy: tap again */
}
/* RESULT body parser (LINK_T_INPUT, 5 bytes incl. type). */
static inline int rin_parse_result(const uint8_t *b, unsigned len, uint16_t *id, uint8_t *result) {
    if (len != LINK_INPUT_RESULT_LEN || b[0] != LINK_T_INPUT || b[1] != LINK_INPUT_RESULT) return 0;
    *id = (uint16_t)(b[2] << 8 | b[3]);
    *result = b[4];
    return 1;
}
