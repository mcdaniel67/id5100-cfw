/* AIS (ITU-R M.1371) position reports as local APRS items, so ships reach Last Heard, Radar, the phone
 * page and KISS apps through the paths that already carry APRS. Receive only. The AX.25 wrapper is
 * made up here: sender AIS, path NOGATE, so that an IGate leaves it alone. */
#ifndef AIS_H
#define AIS_H
#include <stdint.h>

#define AIS_WRAPPED_MAX 96u                 /* longest result */
#define AIS_NAME_BITS 120u                  /* 20 six-bit characters */

/* n bits from bit `at`, most significant first; the caller checks the length. */
static inline uint32_t ais_bits(const uint8_t *m, unsigned at, unsigned n)
{
    uint32_t v = 0;
    while (n--) { v = v << 1 | (m[at >> 3] >> (7u - (at & 7u)) & 1u); ++at; }
    return v;
}
static inline int32_t ais_signed(const uint8_t *m, unsigned at, unsigned n)
{
    uint32_t v = ais_bits(m, at, n), sign = 1u << (n - 1u);
    return (int32_t)(v ^ sign) - (int32_t)sign;
}
static inline uint8_t *ais_digits(uint8_t *p, uint32_t v, unsigned n)
{
    unsigned i;
    for (i = n; i--; v /= 10u) p[i] = (uint8_t)('0' + v % 10u);
    return p + n;
}
static inline uint8_t *ais_text(uint8_t *p, const char *s) { while (*s) *p++ = (uint8_t)*s++; return p; }

/* A CRC-good message without its FCS → an AX.25 UI frame without FCS. 0: no position to show. */
static inline unsigned ais_to_aprs(const uint8_t *m, unsigned length, uint8_t *out)
{
    static const char header[] = "APRS  AIS   NOGATE";
    const unsigned type = m[0] >> 2;
    unsigned sog = 0, lon, lat, cog = 0, name = 0, need = 21, i;
    char table = '/', symbol = 's';
    const char *what = "Ship";
    uint8_t *p = out;
    switch (type) {
    case 1: case 2: case 3: sog = 50; lon = 61; lat = 89; cog = 116; break;
    case 4: lon = 79; lat = 107; table = '\\'; symbol = 'L'; what = "AIS base"; break;
    case 9: sog = 50; lon = 61; lat = 89; cog = 116; symbol = '\''; what = "SAR aircraft"; break;
    case 18: sog = 46; lon = 57; lat = 85; cog = 112; what = "Boat"; break;
    case 19: sog = 46; lon = 57; lat = 85; cog = 112; name = 143; need = 39; what = "Boat"; break;
    case 21: lon = 164; lat = 192; name = 43; need = 34; table = '\\'; symbol = 'N'; what = "Nav aid"; break;
    default: return 0;
    }
    if (length < need) return 0;
    const uint32_t id = ais_bits(m, 8, 30);
    const int32_t x = ais_signed(m, lon, 28), y = ais_signed(m, lat, 27);
    if (id > 999999999u || x > 180 * 600000 || x < -180 * 600000 || y > 90 * 600000 || y < -90 * 600000) return 0;
    for (i = 0; i < 18u; ++i) {
        *p++ = (uint8_t)(header[i] << 1);
        if (i % 6u == 5u) *p++ = i == 17u ? 0x61 : 0x60;
    }
    *p++ = 3; *p++ = 0xf0;
    *p++ = ')';
    p = ais_digits(p, id, 9);
    *p++ = '!';
    /* 1/10000 minute → DDMM.hh, rounded */
    for (i = 0; i < 2u; ++i) {
        const int32_t v = i ? x : y;
        const uint32_t h = ((uint32_t)(v < 0 ? -v : v) + 50u) / 100u;
        p = ais_digits(p, h / 6000u, i ? 3 : 2);
        p = ais_digits(p, h % 6000u / 100u, 2);
        *p++ = '.';
        p = ais_digits(p, h % 100u, 2);
        *p++ = (uint8_t)(i ? (v < 0 ? 'W' : 'E') : v < 0 ? 'S' : 'N');
        *p++ = (uint8_t)(i ? symbol : table);
    }
    if (sog) {
        uint32_t speed = ais_bits(m, sog, 10), course = ais_bits(m, cog, 12);
        if (speed < 1023u) {
            if (type != 9u) speed = (speed + 5u) / 10u;      /* tenths of a knot, but whole knots for aircraft */
            course = course < 3600u ? (course + 5u) / 10u : 0;
            if (!course && ais_bits(m, cog, 12) < 3600u) course = 360;   /* 000 = not known */
            p = ais_digits(p, course, 3); *p++ = '/'; p = ais_digits(p, speed, 3);
        }
    }
    if (name) {
        uint8_t *from = p;
        for (i = 0; i < AIS_NAME_BITS; i += 6u) {
            const uint32_t c = ais_bits(m, name + i, 6);
            if (!c) break;                                   /* @ ends it */
            *p++ = (uint8_t)(c < 32u ? c + 64u : c);
        }
        while (p > from && p[-1] == ' ') --p;
        if (p > from) *p++ = ' ';
    }
    p = ais_text(p, what);
    if (type <= 3u) {
        const uint32_t status = ais_bits(m, 38, 4);
        if (status == 1u) p = ais_text(p, " at anchor");
        else if (status == 5u) p = ais_text(p, " moored");
        else if (status == 7u) p = ais_text(p, " fishing");
        else if (status == 8u) p = ais_text(p, " sailing");
        else if (status == 14u) p = ais_text(p, " SART DISTRESS");
    }
    return (unsigned)(p - out);
}
/* One of ours: the sender address is AIS. */
static inline int ais_frame(const uint8_t *f, unsigned n)
{
    return n > 23u && f[7] == ('A' << 1) && f[8] == ('I' << 1) && f[9] == ('S' << 1) && f[10] == 0x40u && f[16] == ('G' << 1);
}
#endif
