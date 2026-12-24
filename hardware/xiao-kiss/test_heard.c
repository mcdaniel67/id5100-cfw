/* The page's store: order, ships by id, and ships never pushing out APRS frames. */
#include <assert.h>
#include <stdio.h>
#include "main/heard.h"
static struct heard h;
static unsigned ship(uint8_t *f, unsigned id, unsigned lon) { /* a real type 1 message with another id and longitude */
    static const char t[] = "177KQJ5000G?tO`K>RA1wUbN0TKH";
    uint8_t m[21] = {0};
    for (unsigned i = 0, n = 0; i < 28; i++) { unsigned v = t[i] - 48u; if (v > 40) v -= 8; for (int b = 5; b >= 0; b--, n++) if (v >> b & 1) m[n / 8] |= 0x80 >> n % 8; }
    for (unsigned i = 0; i < 30; i++) { unsigned at = 8 + i; m[at / 8] = (uint8_t)((m[at / 8] & ~(0x80 >> at % 8)) | ((id >> (29 - i) & 1) ? 0x80 >> at % 8 : 0)); }
    m[10] ^= (uint8_t)lon; /* low longitude bits */
    unsigned n = ais_to_aprs(m, 21, f); assert(n > 34 && ais_frame(f, n)); return n;
}
int main(void) {
    uint8_t f[MAX_AX] = {0}, s[AIS_WRAPPED_MAX]; const uint8_t *ax; unsigned len; uint32_t at, q;
    assert(!heard_next(&h, 0, &ax, &len, &at));
    for (unsigned i = 0; i < 5; i++) { f[0] = (uint8_t)i; heard_add(&h, f, 20 + i, i); }
    for (unsigned r = 0; r < 100; r++) for (unsigned i = 0; i < 40; i++) heard_add(&h, s, ship(s, 366000000 + i, r & 7), 1000 + r);
    q = 0; for (unsigned i = 0; i < 5; i++) { q = heard_next(&h, q, &ax, &len, &at); assert(q == i + 1 && ax[0] == i && len == 20 + i && at == i); }
    for (unsigned i = 0; i < 40; i++) { uint32_t p = q; q = heard_next(&h, q, &ax, &len, &at); assert(q > p && q == 5 + 99 * 40 + i + 1 && at == 1099); char id[10]; snprintf(id, sizeof id, "%u", 366000000 + i); assert(!memcmp(ax + 24, id, 9)); }
    assert(q == h.seq && !heard_next(&h, q, &ax, &len, &at));
    for (unsigned i = 0; i < 60; i++) heard_add(&h, s, ship(s, 477000000 + i, 0), 5000);    /* more ships than places: the oldest go */
    unsigned n = 0; for (q = 5; (q = heard_next(&h, q, &ax, &len, &at)); n++) { char id[10]; snprintf(id, sizeof id, "%u", 477000012 + n); assert(!memcmp(ax + 24, id, 9)); } assert(n == HEARD_SHIPS);
    for (unsigned i = 0; i < 300; i++) { f[0] = (uint8_t)i; heard_add(&h, f, 30, i); }
    n = 0; for (q = 0; (q = heard_next(&h, q, &ax, &len, &at)); n++) if (n >= HEARD_SHIPS) assert(ax[0] == (uint8_t)(300 - HEARD_FRAMES + n - HEARD_SHIPS)); assert(n == HEARD_FRAMES + HEARD_SHIPS);
    q = h.seq; heard_add(&h, f, MAX_AX + 1, 0); assert(q == h.seq);
    printf("heard: order, ships by id, frames kept: ok (%u bytes)\n", (unsigned)sizeof h);
    return 0;
}
