/* The burst decoder on a simulated ship at the strength measured on the radio: about +-26 counts before the
 * RC nodes, rounded to whole counts, with receiver noise before and after. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "main/ais_burst.h"
#include "../../target/ais.h"
static struct ais_work w;
static double grand(void) { double g = 0; for (int i = 0; i < 12; i++) g += rand() / (double)RAND_MAX; return g - 6; }
static unsigned message(uint8_t *m) {
    static const char t[] = "177KQJ5000G?tO`K>RA1wUbN0TKH";
    memset(m, 0, 23);
    for (unsigned i = 0, n = 0; i < 28; i++) { unsigned v = t[i] - 48u; if (v > 40) v -= 8; for (int b = 5; b >= 0; b--, n++) if (v >> b & 1) m[n / 8] |= 0x80 >> n % 8; }
    const uint16_t c = (uint16_t)~ais_crc(m, 21); m[21] = (uint8_t)c, m[22] = c >> 8;
    return 23;
}
static void burst(uint8_t *x, unsigned n, double strength, double noise, double lead, double level) {
    static uint8_t sym[400]; static double wave[400 * 16]; uint8_t m[23]; unsigned c = 0, l = 0, ones = 0, len = message(m);
    #define PUT(b) (l ^= !(b), sym[c++] = (uint8_t)l)
    for (int i = 0; i < 24; i++) PUT(i & 1);
    for (int i = 0; i < 8; i++) PUT(0x7e >> i & 1);
    for (unsigned i = 0; i < 8 * len; i++) { unsigned b = m[i / 8] >> i % 8 & 1; PUT(b); ones = b ? ones + 1 : 0; if (ones == 5) { PUT(0); ones = 0; } }
    for (int i = 0; i < 8; i++) PUT(0x7e >> i & 1);
    #undef PUT
    for (int i = 0; i < (int)c * 16; i++) { double y = 0, q = 0; for (int j = -24; j <= 24; j++) { double t = j / 16., g = exp(-2 * M_PI * M_PI * .16 * t * t / log(2)); int at = i + j < 0 ? 0 : (i + j) / 16; if (at >= (int)c) at = c - 1; y += g * (sym[at] ? 1 : -1), q += g; } wave[i] = y / q; }
    double a = 0, b = 0, o = 0, held = 0, dt = 1. / (9600 * 64), t = -lead;
    for (unsigned k = 0, i = 0; i < n; k++, t += 1 / 64.) {
        if (k % 4 == 0) held = grand();
        double in = t < 0 || t >= c ? 60 * held : strength * wave[(unsigned)(t * 16)] + noise * held;
        double ia = (in - a) / 1e4, h = (a - b) / 1e5, z = (b - o) / 1e3; a += dt * (ia - h) / 10e-9, b += dt * (h - z) / 1e-9, o += dt * z / 4.7e-9;
        if (k % 16 == 15) { double v = round(level + o); x[i++] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
    }
}
int main(void) {
    uint8_t x[1920], m[AIS_BYTES], want[23]; unsigned ok = 0, wrong = 0; message(want);
    for (unsigned i = 0; i < 60; i++) {
        burst(x, sizeof x, (i & 1 ? 26 : -26) * (1 + (int)(i % 5 - 2) * .05), 3, 60 + i * 1.37, 128 + i % 7);
        unsigned n = ais_decode(&w, x, sizeof x, m); if (n == 21 && !memcmp(m, want, 21)) ok++; else if (n) wrong++;
    }
    printf("AIS bursts at the radio's strength: %u of 60, %u wrong\n", ok, wrong); assert(ok >= 54 && !wrong);
    for (unsigned i = 0; i < 100; i++) { burst(x, sizeof x, 0, 0, 1e6, 128); assert(!ais_decode(&w, x, sizeof x, m)); }
    memset(x, 128, sizeof x); assert(!ais_decode(&w, x, sizeof x, m) && !ais_decode(&w, x, 100, m));
    /* The opening at the very start or end of a recording: nothing is read outside it (own allocation: ASan sees both ends). */
    for (unsigned at = 0; at <= 12; at++) for (unsigned len = 120; len <= 140; len++) {
        uint8_t *y = malloc(len); memset(y, 128, len); y[len / 2] = 200;
        assert(!ais_read(&w, y, len, at, 1000, 1, m) && !ais_read(&w, y, len, len - at, 1000, 1, m) && !ais_read(&w, y, len, at - 13u, 1000, 1, m));
        free(y);
    }
    {   unsigned found = 0, low = 0;
        for (unsigned cut = 0; cut < 40; cut++) {
            static uint8_t whole[1920 + 64]; unsigned s = 99; int32_t scale = 0;
            srand(7); burst(whole, sizeof whole, 26, 1, 8, 128);
            uint8_t *y = malloc(1920); memcpy(y, whole + cut, 1920);
            if (ais_find(y, 1920, &s, &scale) >= 900 && s <= 1) low |= 1u << s;
            const unsigned n = ais_decode(&w, y, 1920, m); assert(!n || (n == 21 && !memcmp(m, want, 21))); found += n != 0;
            free(y);
        }
        printf("AIS bursts cut at the start: %u of 40 read, starts seen %x\n", found, low); assert(low == 3 && found);
    }
    return 0;
}
