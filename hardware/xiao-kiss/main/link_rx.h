#pragma once
/* Receive side of SCI4 link v0 (notes/LINK.md). Pure C: shared by bridge.c
 * and the host test. Feed it each CRC-checked frame body from feed(). */
#include <stdint.h>
#include <string.h>
#include "frames.h"

struct link_rx {
    uint8_t mirror[LINK_BLOCK];    /* runs land here */
    uint8_t published[LINK_BLOCK]; /* snapshot taken at the last commit */
    uint8_t covered[(LINK_BLOCK + 7) / 8];
    uint32_t commits, runs, bad;
    uint8_t gen, complete; /* complete: every byte was written since boot */
    struct link_stats stats;
    uint32_t stats_seen;
    uint32_t polls, receipts;
    uint8_t challenge[4], waiting;
    uint16_t msg_req_id;       /* last LINK_T_MSG RESULT */
    uint8_t msg_state, msg_result;
    uint32_t msg_results;
    uint16_t in_id;            /* last LINK_T_INPUT RESULT */
    uint8_t in_result;
    uint8_t state[LINK_STATE4_LEN]; /* last LINK_T_STATE body; older versions leave the rest zero */
};

enum { LINK_EV_NONE, LINK_EV_AX25, LINK_EV_COMMIT, LINK_EV_STATS, LINK_EV_POLL, LINK_EV_RECEIPT,
       LINK_EV_MSG_RESULT, LINK_EV_INPUT_RESULT, LINK_EV_INFO_REQUEST, LINK_EV_STATE, LINK_EV_MEMORIES, LINK_EV_SETTINGS, LINK_EV_RECORD, LINK_EV_BURST };

/* MAIN does not poll while its receiver holds part of a frame, and never gives that part up. A XIAO that restarts
 * mid-reply leaves one behind, and as we only speak when polled the return path stays dead. STATE without a
 * poll for this long (polls come every ~0.1 s then) means just that: a lone END closes the part, which fails its CRC. */
enum { LINK_STUCK_MS = 2000 };
static inline int link_stuck(uint32_t *polled_at, uint32_t now) { /* on STATE; *polled_at: last poll, END or our start */
    if (now - *polled_at < LINK_STUCK_MS) return 0;
    *polled_at = now;
    return 1;
}
static inline unsigned link_covered_all(const struct link_rx *r) {
    for (unsigned i = 0; i < LINK_BLOCK; i++)
        if (!(r->covered[i / 8] & (1u << (i % 8))))
            return 0;
    return 1;
}

/* Returns an event. For LINK_EV_AX25, ax and ax_len describe a slice of body. */
static inline int link_rx_body(struct link_rx *r, const uint8_t *body, unsigned len,
                               const uint8_t **ax, unsigned *ax_len) {
    if (!len)
        return LINK_EV_NONE;
    switch (body[0]) {
    case LINK_T_AX25:
        if (len < 17)
            break;
        *ax = body + 1;
        *ax_len = len - 1;
        return LINK_EV_AX25;
    case LINK_T_RUN: {
        if (len < 5)
            break;
        unsigned at = (unsigned)body[2] << 8 | body[3], n = len - 4;
        if (n > LINK_RUN_MAX || at + n > LINK_BLOCK)
            break;
        memcpy(r->mirror + at, body + 4, n);
        for (unsigned i = at; i < at + n; i++)
            r->covered[i / 8] |= 1u << (i % 8);
        r->runs++;
        return LINK_EV_NONE;
    }
    case LINK_T_COMMIT:
        if (len != 2)
            break;
        memcpy(r->published, r->mirror, LINK_BLOCK);
        r->gen = body[1];
        r->commits++;
        if (!r->complete)
            r->complete = link_covered_all(r);
        return LINK_EV_COMMIT;
    case LINK_T_HELLO:
        if (len != 6) break;
        if (body[1] == LINK_POLL) {
            memcpy(r->challenge, body + 2, 4);
            r->waiting = 1;
            r->polls++;
            return LINK_EV_POLL;
        }
        if (body[1] == LINK_RECEIPT && r->waiting && !memcmp(body + 2, r->challenge, 4)) {
            r->waiting = 0;
            r->receipts++;
            return LINK_EV_RECEIPT;
        }
        break;
    case LINK_T_INFO: /* rx7 asks who we are in place of a poll; same challenge rules */
        if (len != LINK_INFO_REQUEST_LEN || body[1] != LINK_INFO_REQUEST) break;
        memcpy(r->challenge, body + 2, 4);
        r->waiting = 1;
        r->polls++;
        return LINK_EV_INFO_REQUEST;
    case LINK_T_INPUT:
        if (len != LINK_INPUT_RESULT_LEN || body[1] != LINK_INPUT_RESULT) break;
        r->in_id = (uint16_t)(body[2] << 8 | body[3]);
        r->in_result = body[4];
        return LINK_EV_INPUT_RESULT;
    case LINK_T_MSG:
        if (len != LINK_MSG_RESULT_LEN || body[1] != LINK_MSG_RESULT) break;
        r->msg_req_id = (uint16_t)(body[2] << 8 | body[3]);
        r->msg_state = body[4];
        r->msg_result = body[5];
        r->msg_results++;
        return LINK_EV_MSG_RESULT;
    case LINK_T_STATE:
        if (!(len == LINK_STATE_LEN && body[1] == LINK_STATE_V) &&
            !(len == LINK_STATE3_LEN && body[1] == LINK_STATE_V3) &&
            !(len == LINK_STATE4_LEN && body[1] == LINK_STATE_V4)) break;
        memset(r->state, 0, sizeof r->state);
        memcpy(r->state, body, len);
        return LINK_EV_STATE;
    case LINK_T_MEMORIES: /* handled in place: ax/ax_len describe the body after the type */
        *ax = body + 1;
        *ax_len = len - 1;
        return LINK_EV_MEMORIES;
    case LINK_T_SETTINGS: /* the same */
        *ax = body + 1;
        *ax_len = len - 1;
        return LINK_EV_SETTINGS;
    case LINK_T_RECORD:
        *ax = body + 1;
        *ax_len = len - 1;
        return LINK_EV_RECORD;
    case LINK_T_BURST:
        *ax = body + 1;
        *ax_len = len - 1;
        return LINK_EV_BURST;
    case LINK_T_STATS:
        if (len != 1 + sizeof(struct link_stats))
            break;
        memcpy(&r->stats, body + 1, sizeof r->stats);
        r->stats_seen++;
        return LINK_EV_STATS;
    }
    r->bad++;
    return LINK_EV_NONE;
}

static inline uint32_t link_be32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* Answer an identity request: station IPv4 (0.0.0.0 = not joined) and build id. */
static inline unsigned link_info_reply(uint8_t *wire, const struct link_rx *r, const uint8_t ip[4],
                                       const char *build) {
    uint8_t b[LINK_INFO_REPLY_LEN - 1] = {LINK_INFO_REPLY};
    memcpy(b + 1, r->challenge, 4);
    memcpy(b + 5, ip, 4);
    for (unsigned i = 0; i < 8 && build[i]; i++) b[9 + i] = (uint8_t)build[i];
    return encode_typed(wire, LINK_T_INFO, b, sizeof b, 0, 0);
}

static inline unsigned link_reply(uint8_t *wire, const struct link_rx *r, int subscribed) {
    uint8_t b[6] = {LINK_REPLY};
    memcpy(b + 1, r->challenge, 4);
    b[5] = !!subscribed;
    return encode_typed(wire, LINK_T_HELLO, b, sizeof b, 0, 0);
}
