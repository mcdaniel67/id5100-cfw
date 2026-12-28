#pragma once
/* AIS bursts from MAIN (LINK_T_BURST in frames.h) → frames as APRS items (target/ais.h). The link loop collects the
 * pieces; a lower-priority task decodes (tens of ms), one burst at a time. All memory is borrowed per burst. */
#include <stdatomic.h>
#include <stdlib.h>
#ifndef AIS_ALLOC
#define AIS_ALLOC(n) malloc(n)               /* given back with free() */
#endif
#define AIS_PATHS 64                         /* as good as 128 on the recorded bursts, in 8 KB */
#include "ais_burst.h"
#include "../../../target/ais.h"
enum { BURST_PIECE = 256, BURST_PIECES = 5, BURST_N = BURST_PIECE * BURST_PIECES, BURST_HEAD = 8 };
struct burst { struct ais_work work; uint8_t ring[BURST_N], wave[BURST_N]; uint16_t start; };
struct ais_rx {
    struct burst *b;                         /* being collected (step 0) or decoded (step 1) */
    atomic_uint step;                        /* 0 the link loop's, 1 the decoder's, 2 done: the link loop's */
    unsigned have; uint16_t id;
    uint8_t frame[AIS_WRAPPED_MAX]; unsigned frame_len, message;
    unsigned bursts, read, shown, dropped;   /* complete, decoded, with a position, given up */
};
/* One piece, after the type byte. 1: the burst is complete, wake the decoder. */
static inline int ais_rx_piece(struct ais_rx *r, const uint8_t *p, unsigned n) {
    if (n != BURST_HEAD + BURST_PIECE || p[2] >= BURST_PIECES) return 0;
    const unsigned id = (unsigned)p[0] << 8 | p[1], start = (unsigned)p[4] << 8 | p[5];
    if (start >= BURST_N) return 0;
    if (atomic_load(&r->step)) { r->dropped += p[2] == 0; return 0; }
    if (p[2] == 0) {
        if (r->b) r->dropped++;              /* the previous one never finished */
        else r->b = AIS_ALLOC(sizeof *r->b);
        if (!r->b) { r->dropped++; return 0; }
        r->id = (uint16_t)id; r->have = 0; r->b->start = (uint16_t)start;
    }
    if (!r->b) return 0;
    if (r->id != id || p[2] != r->have) { free(r->b); r->b = 0; r->dropped++; return 0; }
    memcpy(r->b->ring + BURST_PIECE * p[2], p + BURST_HEAD, BURST_PIECE);
    if (++r->have < BURST_PIECES) return 0;
    r->bursts++;
    atomic_store(&r->step, 1);
    return 1;
}
/* The decoder's part. */
static inline void ais_rx_decode(struct ais_rx *r) {
    uint8_t m[AIS_BYTES];
    if (atomic_load(&r->step) != 1) return;
    struct burst *b = r->b;
    memcpy(b->wave, b->ring + b->start, BURST_N - b->start);
    memcpy(b->wave + BURST_N - b->start, b->ring, b->start);
    r->message = ais_decode(&b->work, b->wave, BURST_N, m);
    r->frame_len = r->message ? ais_to_aprs(m, r->message, r->frame) : 0;
    atomic_store(&r->step, 2);
}
/* Length of a finished frame in r->frame, else 0. Valid until the next piece. */
static inline unsigned ais_rx_take(struct ais_rx *r) {
    if (atomic_load(&r->step) != 2) return 0;
    free(r->b); r->b = 0;
    r->read += r->message != 0; r->shown += r->frame_len != 0;
    const unsigned n = r->frame_len;
    atomic_store(&r->step, 0);
    return n;
}
