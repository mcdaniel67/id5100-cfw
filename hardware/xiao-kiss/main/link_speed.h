#pragma once
/* XIAO side of the link4 baud step-up (notes/LINK.md "link4"). Pure C, shared
 * by bridge.c and the host test. MAIN offers 153,600 at 9600; the XIAO accepts,
 * switches once its ACCEPT has left, and drops back to 9600 by itself after
 * LSPEED_SILENCE_MS without a valid frame. MAIN does the same on its side when
 * its polls stop being answered, so either side's reset converges on 9600. */
#include <stdint.h>
#include "frames.h"

#define LSPEED_SILENCE_MS 1500u

struct lspeed {
    uint8_t brr; /* LINK_BRR_SLOW or LINK_BRR_FAST */
    uint8_t burst; /* this fast session takes unpaced app replies */
    uint32_t last_valid_ms, switches, fallbacks, refused;
};
static inline void lspeed_init(struct lspeed *s) { s->brr = LINK_BRR_SLOW; s->burst = 0; }
/* App polls are answered at 9600, or at 153,600 when MAIN buffers reception. */
static inline int lspeed_apps(const struct lspeed *s) { return s->brr == LINK_BRR_SLOW || s->burst; }
static inline unsigned lspeed_baud(const struct lspeed *s) { return s->brr == LINK_BRR_FAST ? 153600u : 9600u; }
static inline void lspeed_valid(struct lspeed *s, uint32_t now) { s->last_valid_ms = now; }
/* An offer the XIAO can take: only 153,600, only from 9600. Notes whether MAIN
 * buffers reception (LINK_CAPS_BURST). */
static inline int lspeed_offer_ok(struct lspeed *s, uint8_t brr) {
    if ((brr == LINK_BRR_FAST || brr == LINK_CAPS_BURST) && s->brr == LINK_BRR_SLOW) {
        s->burst = brr == LINK_CAPS_BURST;
        return 1;
    }
    s->refused++;
    return 0;
}
/* Call once the ACCEPT has fully left the UART. */
static inline void lspeed_switch(struct lspeed *s, uint32_t now) {
    s->brr = LINK_BRR_FAST;
    s->last_valid_ms = now;
    s->switches++;
}
/* 1 when the caller must return the UART to 9600. */
static inline int lspeed_expired(struct lspeed *s, uint32_t now) {
    if (s->brr != LINK_BRR_FAST || now - s->last_valid_ms < LSPEED_SILENCE_MS) return 0;
    s->brr = LINK_BRR_SLOW;
    s->burst = 0;
    s->fallbacks++;
    return 1;
}
