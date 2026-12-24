/* Burst pieces as MAIN sends them → one APRS item, with every way the pieces can go wrong. */
#define main burst_main
#include "main/ais_rx.h"
#include "test_ais_burst.c"
#undef main
static uint8_t piece[BURST_HEAD + BURST_PIECE];
static const uint8_t *cut(const uint8_t *ring, unsigned id, unsigned k, unsigned start) {
    const uint8_t h[BURST_HEAD] = {id >> 8, id, k, 0, start >> 8, start, 1, 0};
    memcpy(piece, h, sizeof h); memcpy(piece + BURST_HEAD, ring + BURST_PIECE * k, BURST_PIECE);
    return piece;
}
int main(void) {
    static struct ais_rx r; uint8_t line[BURST_N], ring[BURST_N];
    const unsigned size = sizeof piece, start = 777;
    burst(line, BURST_N, 26, 3, 90, 128);
    for (unsigned i = 0; i < BURST_N; i++) ring[(start + i) % BURST_N] = line[i];
    for (unsigned k = 0; k < 5; k++) assert(ais_rx_piece(&r, cut(ring, 9, k, start), size) == (k == 4) && !ais_rx_take(&r));
    assert(!ais_rx_piece(&r, cut(ring, 10, 0, start), size) && r.dropped == 1);   /* the decoder is busy */
    ais_rx_decode(&r);
    const unsigned n = ais_rx_take(&r);
    assert(n > 40 && r.frame[23] == ')' && !memcmp(r.frame + 24, "477553000!", 10) && !r.b && r.bursts == 1 && r.read == 1 && r.shown == 1);
    assert(!ais_rx_take(&r));
    /* The rest of the refused burst, a gap, a restart, and nonsense. */
    for (unsigned k = 1; k < 5; k++) assert(!ais_rx_piece(&r, cut(ring, 10, k, start), size));
    assert(!r.b && r.dropped == 1);
    ais_rx_piece(&r, cut(ring, 11, 0, start), size); ais_rx_piece(&r, cut(ring, 11, 2, start), size); assert(!r.b && r.dropped == 2);
    ais_rx_piece(&r, cut(ring, 12, 0, start), size); ais_rx_piece(&r, cut(ring, 13, 0, start), size); assert(r.b && r.dropped == 3);
    assert(!ais_rx_piece(&r, cut(ring, 13, 1, BURST_N), size) && !ais_rx_piece(&r, piece, size - 1));
    piece[2] = 5; piece[4] = 0; assert(!ais_rx_piece(&r, piece, size));
    /* Noise ends without a frame and gives the memory back. */
    memset(ring, 128, sizeof ring);
    for (unsigned k = 0; k < 5; k++) ais_rx_piece(&r, cut(ring, 14, k, 0), size);
    ais_rx_decode(&r); assert(!ais_rx_take(&r) && !r.b && r.bursts == 2 && r.read == 1);
    puts("AIS pieces from the radio: one ship, five broken deliveries passed");
    return 0;
}
