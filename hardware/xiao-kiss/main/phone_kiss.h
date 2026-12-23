#pragma once
/* The phone's side of the KISS TNC on the XIAO (notes/LINK.md "Phone KISS TNC").
 * Pure C, shared by bridge.c and the host test (test_kiss.c).
 *
 * Every KISS data frame on port 0 is queued and offered to MAIN as it is; other
 * KISS commands are ignored. MAIN decides whether it may go on the air. */
#include <stdint.h>
#include <string.h>
#include "frames.h"
#include "../../../target/link_msg.h"

enum { PKISS_OK, PKISS_NOT_DATA, PKISS_BAD_LENGTH, PKISS_DUP, PKISS_FULL, PKISS_REASONS,
       PKISS_COMMAND }; /* KISS command 06: a Radio API request (radio_api.h) */

/* --- KISS from the phone ------------------------------------------------------- */
struct pkiss {
    uint8_t buf[MAX_AX + 2];
    unsigned n;
    uint8_t esc, active, overflow;
};
/* Returns PKISS_OK with frame/len (AX.25, command byte removed) for a complete
 * port-0 data frame, PKISS_COMMAND with the body of a command 06, PKISS_NOT_DATA for another KISS command, else -1. */
static inline int pkiss_feed(struct pkiss *k, uint8_t c, const uint8_t **frame, unsigned *len) {
    if (c == END) {
        int r = -1;
        if (k->active && !k->esc && !k->overflow && k->n) {
            if (k->buf[0] == 0x06 && k->n > 1) { *frame = k->buf + 1; *len = k->n - 1; r = PKISS_COMMAND; }
            else if (k->buf[0] != 0x00) r = PKISS_NOT_DATA;
            else if (k->n > 1) { *frame = k->buf + 1; *len = k->n - 1; r = PKISS_OK; }
        }
        k->active = 1; k->n = 0; k->esc = 0; k->overflow = 0;
        return r;
    }
    if (!k->active) return -1;
    if (k->esc) {
        k->esc = 0;
        if (c == 0xdc) c = END;
        else if (c == 0xdd) c = ESC;
        else { k->overflow = 1; return -1; } /* invalid escape: drop the frame */
    } else if (c == ESC) {
        k->esc = 1;
        return -1;
    }
    if (k->n >= sizeof k->buf) { k->overflow = 1; return -1; }
    k->buf[k->n++] = c;
    return -1;
}
/* A BLE disconnect or new subscriber: a partial frame is discarded, never resumed. */
static inline void pkiss_reset(struct pkiss *k) { k->n = 0; k->esc = 0; k->active = 0; k->overflow = 0; }

/* --- outbox ---------------------------------------------------------------------- */
#define POUT_N 4u
#define POUT_TTL_MS 60000u       /* a request older than this is dropped, never sent late */
#define POUT_REOFFER_MS 3000u    /* no RESULT for an offer: offer the same req_id again */
#define POUT_BACKOFF_MS 5000u    /* after BUSY/RATE */
enum { POUT_FREE, POUT_QUEUED, POUT_OFFERED, POUT_ACCEPTED };
struct pout_entry {
    struct link_msg_req q;
    uint32_t at_ms, try_ms;
    uint16_t req_id;
    uint8_t state;
};
struct pout {
    struct pout_entry e[POUT_N];
    uint16_t next_id;
    uint32_t reasons[PKISS_REASONS];
    uint32_t queued, offered, accepted, sent, failed, rejected, expired;
    uint8_t last_state, last_result;
};

/* One complete frame from the phone -> queue. Returns a PKISS_* reason. */
static inline int pout_add_frame(struct pout *o, const uint8_t *f, unsigned n, uint32_t now) {
    struct link_msg_req q;
    int r = n >= 17 && n <= LINK_FRAME_MAX ? PKISS_OK : PKISS_BAD_LENGTH;
    if (r == PKISS_OK) {
        memset(&q, 0, sizeof q);
        q.len = (uint8_t)n;
        memcpy(q.frame, f, n);
        unsigned i, slot = POUT_N;
        for (i = 0; i < POUT_N; i++) {
            if (o->e[i].state != POUT_FREE && !memcmp(&o->e[i].q, &q, sizeof q)) { r = PKISS_DUP; break; }
            if (o->e[i].state == POUT_FREE && slot == POUT_N) slot = i;
        }
        if (r == PKISS_OK && slot == POUT_N) r = PKISS_FULL;
        if (r == PKISS_OK) {
            struct pout_entry *e = &o->e[slot];
            e->q = q;
            e->at_ms = now;
            e->try_ms = now;
            if (!++o->next_id) ++o->next_id;
            e->req_id = o->next_id;
            e->state = POUT_QUEUED;
            o->queued++;
        }
    }
    o->reasons[r]++;
    return r;
}
static inline void pout_expire(struct pout *o, uint32_t now) {
    for (unsigned i = 0; i < POUT_N; i++)
        if (o->e[i].state != POUT_FREE && now - o->e[i].at_ms >= POUT_TTL_MS) {
            o->e[i].state = POUT_FREE;
            o->expired++;
        }
}
/* The request to offer on this poll, or 0. ACCEPTED requests wait for the
 * radio's SENT/FAILED; an unanswered offer is repeated with the same req_id. */
static inline struct pout_entry *pout_next(struct pout *o, uint32_t now) {
    struct pout_entry *best = 0;
    pout_expire(o, now);
    for (unsigned i = 0; i < POUT_N; i++) {
        struct pout_entry *e = &o->e[i];
        if (e->state == POUT_ACCEPTED) return 0; /* one at a time, in order */
        if (e->state == POUT_OFFERED && now - e->try_ms < POUT_REOFFER_MS) return 0;
        if ((e->state == POUT_QUEUED && (int32_t)(now - e->try_ms) >= 0) || e->state == POUT_OFFERED)
            if (!best || (int32_t)(e->at_ms - best->at_ms) < 0) best = e;
    }
    return best;
}
static inline unsigned pout_offer(uint8_t *wire, const uint8_t seq[4], struct pout *o,
                                  struct pout_entry *e, uint32_t now) {
    uint8_t b[LINK_MSG_OFFER_FIXED - 1 + LINK_FRAME_MAX];
    unsigned n = 0;
    b[n++] = LINK_MSG_OFFER;
    memcpy(b + n, seq, 4); n += 4;
    b[n++] = (uint8_t)(e->req_id >> 8); b[n++] = (uint8_t)e->req_id;
    memcpy(b + n, e->q.frame, e->q.len); n += e->q.len;
    if (e->state == POUT_QUEUED) o->offered++;
    e->state = POUT_OFFERED;
    e->try_ms = now;
    return encode_typed(wire, LINK_T_MSG, b, n, 0, 0);
}
static inline void pout_result(struct pout *o, uint16_t req_id, uint8_t state, uint8_t result, uint32_t now) {
    o->last_state = state;
    o->last_result = result;
    for (unsigned i = 0; i < POUT_N; i++) {
        struct pout_entry *e = &o->e[i];
        if (e->state == POUT_FREE || e->req_id != req_id) continue;
        if (state == LINK_BOX_ACCEPTED) {
            if (e->state != POUT_ACCEPTED) o->accepted++;
            e->state = POUT_ACCEPTED;
        } else if (state == LINK_BOX_SENT) {
            e->state = POUT_FREE; o->sent++;
        } else if (state == LINK_BOX_FAILED) {
            e->state = POUT_FREE; o->failed++; /* the phone's own APRS retry decides */
        } else if (state == LINK_BOX_REJECTED &&
                   (result == LINK_MSG_BUSY || result == LINK_MSG_RATE)) {
            e->state = POUT_QUEUED; e->try_ms = now + POUT_BACKOFF_MS;
        } else if (state == LINK_BOX_REJECTED) {
            e->state = POUT_FREE; o->rejected++;
        }
        return;
    }
}
