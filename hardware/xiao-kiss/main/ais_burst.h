#pragma once
/* Read one AIS burst from discriminator samples (38400/s, 8 bits) recorded behind the radio's three RC nodes, which
 * take 35 dB off at 4.8 kHz. Undoing them would lift the rounding noise over the data, so this goes the other way: it
 * keeps the AIS_PATHS likeliest bit sequences and compares the wave each would have made with the samples
 * (an M-algorithm sequence decoder). Integers only. Tables: GMSK BT 0.4 through the nodes, notes/APRS-RADAR.md. */
#include <stdint.h>
#include <string.h>
#ifndef AIS_PATHS
#define AIS_PATHS 128
#endif
enum { AIS_SYMBOLS = 245, AIS_OPENING = 32, AIS_BYTES = 40 };
static const int16_t ais_pulse[128] = { /* x4096 */
    0, 0, 0, 0, 0, 0, 2, 8, 27, 67, 129, 207, 287, 356, 408, 442,
    462, 472, 475, 472, 465, 455, 444, 431, 418, 404, 390, 376, 362, 349, 335, 322,
    310, 298, 286, 275, 264, 254, 244, 234, 225, 216, 207, 199, 191, 184, 176, 169,
    163, 156, 150, 144, 138, 133, 127, 122, 117, 113, 108, 104, 100, 96, 92, 88,
    85, 82, 78, 75, 72, 69, 67, 64, 61, 59, 57, 54, 52, 50, 48, 46,
    44, 43, 41, 39, 38, 36, 35, 33, 32, 31, 30, 28, 27, 26, 25, 24,
    23, 22, 21, 20, 20, 19, 18, 17, 17, 16, 15, 15, 14, 14, 13, 13,
    12, 12, 11, 11, 10, 10, 9, 9, 9, 8, 8, 8, 7, 7, 7, 7};
static const int16_t ais_open[104] = { /* x8192, free of level, slope and start-up decay */
    719, 483, 250, 12, -230, -467, -693, -890, -1027, -1071, -1010, -859, -639, -373, -81, 210,
    459, 629, 702, 687, 605, 473, 311, 145, 14, -46, -17, 90, 256, 463, 690, 912,
    1092, 1190, 1192, 1107, 954, 754, 525, 294, 99, -22, -53, -3, 108, 261, 438, 611,
    744, 797, 755, 629, 437, 199, -66, -332, -561, -713, -775, -753, -670, -543, -392, -243,
    -134, -102, -165, -312, -523, -780, -1062, -1345, -1589, -1757, -1833, -1826, -1756, -1641, -1497, -1333,
    -1158, -977, -795, -615, -439, -269, -105, 52, 201, 343, 476, 601, 719, 829, 932, 1027,
    1116, 1196, 1265, 1308, 1293, 1191, 990, 712};
static const int16_t ais_drift[4][104] = { /* x16384, orthonormal */
    {-1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607,
    -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607,
    -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607,
    -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607,
    -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607,
    -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607,
    -1607, -1607, -1607, -1607, -1607, -1607, -1607, -1607},
    {-2756, -2703, -2649, -2596, -2542, -2488, -2435, -2381, -2328, -2274, -2221, -2167, -2114, -2060, -2007, -1953,
    -1900, -1846, -1793, -1739, -1686, -1632, -1579, -1525, -1472, -1418, -1365, -1311, -1258, -1204, -1151, -1097,
    -1044, -990, -937, -883, -829, -776, -722, -669, -615, -562, -508, -455, -401, -348, -294, -241,
    -187, -134, -80, -27, 27, 80, 134, 187, 241, 294, 348, 401, 455, 508, 562, 615,
    669, 722, 776, 829, 883, 937, 990, 1044, 1097, 1151, 1204, 1258, 1311, 1365, 1418, 1472,
    1525, 1579, 1632, 1686, 1739, 1793, 1846, 1900, 1953, 2007, 2060, 2114, 2167, 2221, 2274, 2328,
    2381, 2435, 2488, 2542, 2596, 2649, 2703, 2756},
    {-5190, -4717, -4269, -3845, -3444, -3064, -2706, -2368, -2050, -1749, -1466, -1200, -950, -715, -495, -289,
    -96, 84, 252, 409, 554, 689, 813, 928, 1033, 1130, 1218, 1298, 1370, 1435, 1493, 1544,
    1589, 1627, 1660, 1687, 1709, 1725, 1737, 1744, 1746, 1744, 1738, 1728, 1715, 1698, 1677, 1653,
    1626, 1596, 1564, 1528, 1490, 1449, 1406, 1361, 1314, 1264, 1213, 1160, 1105, 1048, 989, 929,
    868, 805, 740, 674, 607, 539, 470, 400, 328, 256, 182, 108, 33, -43, -120, -198,
    -276, -355, -435, -515, -596, -677, -759, -842, -925, -1009, -1093, -1177, -1262, -1347, -1433, -1519,
    -1605, -1692, -1779, -1866, -1954, -2042, -2130, -2219},
    {-8802, -5864, -3556, -1760, -378, 669, 1447, 2009, 2398, 2649, 2790, 2846, 2834, 2771, 2668, 2536,
    2383, 2215, 2038, 1855, 1670, 1486, 1304, 1126, 954, 788, 628, 476, 331, 194, 65, -56,
    -170, -276, -374, -465, -550, -627, -698, -762, -820, -873, -919, -960, -996, -1027, -1052, -1074,
    -1090, -1103, -1111, -1115, -1116, -1113, -1107, -1097, -1085, -1069, -1050, -1029, -1005, -978, -950, -918,
    -885, -850, -812, -773, -732, -689, -645, -598, -551, -502, -451, -399, -346, -292, -237, -180,
    -122, -64, -4, 56, 118, 180, 243, 307, 371, 436, 502, 569, 636, 704, 772, 841,
    910, 980, 1050, 1121, 1192, 1264, 1336, 1408}};
#define AIS_OPEN_ENERGY 68085957LL
struct ais_path { uint32_t cost; int32_t level; uint32_t recent; uint8_t bits[32]; };   /* recent: newest symbol in bit 0 */
struct ais_work {
    int16_t wave[4][8][16];              /* what 4 symbols add to each of the 4 samples of a step */
    struct ais_path a[AIS_PATHS], b[AIS_PATHS];
    struct { uint32_t cost; int32_t level; uint8_t from, bit; } next[2 * AIS_PATHS];
};
static inline uint16_t ais_crc(const uint8_t *p, unsigned n) {
    uint16_t c = 0xffff;
    while (n--) { c ^= *p++; for (unsigned k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0x8408 : c >> 1; }
    return c;
}
/* Where the training and flag fit best. Returns the fit in thousandths; *scale is the deviation in counts x256. */
static inline unsigned ais_find(const uint8_t *x, unsigned n, unsigned *start, int32_t *scale) {
    unsigned best = 0;
    for (unsigned i = 0; i + 8 + 4 * 190 < n; i++) {
        int32_t dot = 0, mean = x[i + 24], d[4] = {0}; int64_t e = 0;
        for (unsigned k = 0; k < 104; k++) {
            const int32_t v = x[i + 24 + k] - mean;
            dot += v * ais_open[k]; e += v * v;
            for (unsigned j = 0; j < 4; j++) d[j] += v * ais_drift[j][k];
        }
        for (unsigned j = 0; j < 4; j++) e -= ((int64_t)d[j] * d[j]) >> 28;
        if (e < 20) continue;
        const unsigned fit = (unsigned)((int64_t)dot * dot / (AIS_OPEN_ENERGY / 1000) / e);
        if (fit > best) { best = fit; *start = i; *scale = (int32_t)((int64_t)dot * 8192 * 256 / AIS_OPEN_ENERGY); }
    }
    return best;
}
/* The symbols → message bytes without FCS, 0 if it is none. */
static inline unsigned ais_unpack(const uint8_t *bits, unsigned count, uint8_t *out) {
    unsigned n = 0, ones = 0, last = 0;   /* the opening ends on level 0 or 1, set by the caller in bit 0 of the stream */
    memset(out, 0, AIS_BYTES);
    last = bits[0] & 1;
    for (unsigned k = 1; k < count; k++) {
        const unsigned s = bits[k >> 3] >> (k & 7) & 1, b = s == last; last = s;
        if (b) { if (++ones > 5) return 0; }
        else { const unsigned stuffed = ones == 5; ones = 0; if (stuffed) continue; }
        if (n >= 8 * AIS_BYTES) return 0;
        out[n >> 3] |= (uint8_t)(b << (n & 7)); n++;
    }
    if (n % 8 || n < 88 || ais_crc(out, n / 8) != 0xf0b8) return 0;
    return n / 8 - 2;
}
/* Reads from 8 samples before the opening at start. 0 if that or the opening's 128 samples are not all there. */
static inline unsigned ais_read(struct ais_work *w, const uint8_t *x, unsigned n, unsigned start, int32_t scale, unsigned follow, uint8_t *out) {
    if (start < 8 || start - 8 > n || n - (start - 8) < 128) return 0;
    /* The opening as sent: 24 bits 0101.., then the flag 01111110, NRZI from level 0. Newest in bit 0. */
    uint32_t opening = 0; unsigned level = 0;
    for (unsigned k = 0; k < 32; k++) { const unsigned b = k < 24 ? k & 1 : k > 24 && k < 31; if (!b) level ^= 1; opening = opening << 1 | level; }
    for (unsigned t = 0; t < 4; t++) for (unsigned g = 0; g < 8; g++) for (unsigned v = 0; v < 16; v++) {
        int32_t s = 0;
        for (unsigned j = 0; j < 4; j++) { const int32_t p = ais_pulse[4 * (4 * g + j) + t]; s += v >> j & 1 ? p : -p; }
        w->wave[t][g][v] = (int16_t)((int64_t)s * scale >> 14);          /* counts x64 */
    }
    /* Level at the end of the opening: the average error of its last 12 symbols. */
    int32_t dc = 0;
    x += start - 8; n -= start - 8;
    for (unsigned k = 20; k < 32; k++) {
        /* symbols before the first count as nothing */
        for (unsigned t = 0; t < 4; t++) { int32_t s = 0; for (unsigned j = 0; j <= k; j++) { const int32_t p = ais_pulse[4 * j + t]; s += opening >> (31 - k + j) & 1 ? p : -p; } dc += x[4 * k + t] * 64 - (int32_t)((int64_t)s * scale >> 14); }
    }
    dc /= 48;
    struct ais_path *a = w->a, *b = w->b; unsigned count = 1;
    memset(a, 0, sizeof *a); a->level = dc * 16; a->recent = opening; a->bits[0] = opening & 1;
    for (unsigned k = 32; k < AIS_SYMBOLS && 4 * k + 4 <= n; k++) {
        for (unsigned i = 0; i < count; i++) {
          int32_t past[4];                                                 /* all but the newest four symbols, the same for both */
          for (unsigned t = 0; t < 4; t++) { uint32_t r = a[i].recent >> 3; past[t] = 0; for (unsigned g = 1; g < 8; g++, r >>= 4) past[t] += w->wave[t][g][r & 15]; }
          for (unsigned s = 0; s < 2; s++) {
            const unsigned r = (a[i].recent << 1 | s) & 15; uint32_t c = a[i].cost; int32_t sum = 0;
            for (unsigned t = 0; t < 4; t++) { int32_t e = x[4 * k + t] * 64 - past[t] - w->wave[t][0][r] - a[i].level / 16; if (e > 2000) e = 2000; if (e < -2000) e = -2000; sum += e; c += (uint32_t)(e * e) >> 4; }
            w->next[2 * i + s].cost = c; w->next[2 * i + s].level = a[i].level + sum * (int32_t)follow / 16; w->next[2 * i + s].from = (uint8_t)i; w->next[2 * i + s].bit = (uint8_t)s;
          }
        }
        unsigned m = 2 * count, keep = m < AIS_PATHS ? m : AIS_PATHS;
        for (int lo = 0, hi = (int)m - 1, want = (int)keep - 1; m > keep && lo < hi;) {   /* quickselect: the cheapest first, in no order */
            const uint32_t pivot = w->next[(lo + hi) / 2].cost; int i = lo, j = hi;
            while (i <= j) {
                while (w->next[i].cost < pivot) i++;
                while (w->next[j].cost > pivot) j--;
                if (i <= j) { __typeof__(w->next[0]) q = w->next[i]; w->next[i++] = w->next[j]; w->next[j--] = q; }
            }
            if (want <= j) hi = j; else if (want >= i) lo = i; else break;
        }
        const unsigned at = k - 31;
        for (unsigned i = 0; i < keep; i++) {
            b[i] = a[w->next[i].from]; b[i].cost = w->next[i].cost; b[i].level = w->next[i].level; b[i].recent = b[i].recent << 1 | w->next[i].bit;
            if (w->next[i].bit) b[i].bits[at >> 3] |= (uint8_t)(1u << (at & 7));
            const uint32_t edge = (b[i].recent ^ b[i].recent >> 1) & 255;  /* 1 where the level changed */
            if (edge == 0x81 && at > 100) { const unsigned got = ais_unpack(b[i].bits, at - 7, out); if (got) return got; }
        }
        struct ais_path *q = a; a = b; b = q; count = keep;
    }
    return 0;
}
/* A recording → a message without FCS. A few tries around the measured timing and strength, the likeliest first. */
static inline unsigned ais_decode(struct ais_work *w, const uint8_t *x, unsigned n, uint8_t out[AIS_BYTES]) {
    static const struct { int8_t shift; uint8_t scale, follow; } tries[] = {{0,64,1},{0,64,0},{0,69,1},{0,60,1},{-1,64,1},{1,64,1},{0,64,3}};
    unsigned start = 0; int32_t scale = 0;
    if (n < 900 || ais_find(x, n, &start, &scale) < 900) return 0;
    for (unsigned i = 0; i < sizeof tries / sizeof *tries; i++) {
        if (tries[i].shift < 0 && start < (unsigned)-tries[i].shift) continue;   /* before the recording */
        const unsigned got = ais_read(w, x, n, start + (unsigned)tries[i].shift, scale * tries[i].scale / 64, tries[i].follow, out);
        if (got) return got;
    }
    return 0;
}
