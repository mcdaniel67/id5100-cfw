#pragma once
/* What the web page can still ask for: the last APRS frames, and apart from them the latest report of
 * each ship, so that a busy harbour does not push out the stations. One sequence counts both. */
#include <stdint.h>
#include <string.h>
#include "frames.h"
#include "../../../target/ais.h"

enum { HEARD_FRAMES = 128, HEARD_SHIPS = 48 };
struct heard_slot { uint32_t seq, at_ms; uint16_t len; uint8_t ax[MAX_AX]; };
struct heard_ship { uint32_t seq, at_ms; uint16_t len; uint8_t ax[AIS_WRAPPED_MAX]; };
struct heard {
    uint32_t seq;    /* last given out, 0 = none */
    uint32_t frames; /* APRS frames stored; the newest is ring[(frames - 1) % HEARD_FRAMES] */
    struct heard_slot ring[HEARD_FRAMES];
    struct heard_ship ships[HEARD_SHIPS];
};
static inline void heard_add(struct heard *h, const uint8_t *ax, unsigned len, uint32_t now) {
    if (len > MAX_AX) return;
    if (len <= AIS_WRAPPED_MAX && len >= 34 && ais_frame(ax, len)) { /* ax[24..32] is the nine-digit id */
        struct heard_ship *s = h->ships;
        for (unsigned i = 0; i < HEARD_SHIPS; i++) {
            struct heard_ship *p = &h->ships[i];
            if (p->seq && !memcmp(p->ax + 24, ax + 24, 9)) { s = p; break; }
            if (p->seq < s->seq) s = p; /* a free place, or the ship heard longest ago */
        }
        s->seq = ++h->seq, s->at_ms = now, s->len = (uint16_t)len;
        memcpy(s->ax, ax, len);
        return;
    }
    struct heard_slot *s = &h->ring[h->frames++ % HEARD_FRAMES];
    s->seq = ++h->seq, s->at_ms = now, s->len = (uint16_t)len;
    memcpy(s->ax, ax, len);
}
/* The oldest entry newer than `since`; 0 when there is none. */
static inline uint32_t heard_next(const struct heard *h, uint32_t since, const uint8_t **ax, unsigned *len, uint32_t *at) {
    uint32_t best = 0;
    #define HEARD_LOOK(p) if ((p)->seq > since && (!best || (p)->seq < best)) best = (p)->seq, *ax = (p)->ax, *len = (p)->len, *at = (p)->at_ms
    for (unsigned i = 0; i < HEARD_FRAMES; i++) HEARD_LOOK(&h->ring[i]);
    for (unsigned i = 0; i < HEARD_SHIPS; i++) HEARD_LOOK(&h->ships[i]);
    #undef HEARD_LOOK
    return best;
}
