#include "aprs_gps.h"

static int coordinate(const uint8_t *s, unsigned nd, unsigned limit, uint8_t positive,
                      uint8_t negative, uint8_t *out)
{
    unsigned i, degree = 0, minutes = 0;
    for (i = 0; i < nd + 6u; ++i) if (s[i] < '0' || s[i] > '9') return 0;
    if (s[nd+6u] != positive && s[nd+6u] != negative) return 0;
    for (i = 0; i < nd; ++i) degree = degree * 10u + (s[i] - '0');
    for (i = nd; i < nd + 5u; ++i) minutes = minutes * 10u + (s[i] - '0');
    if (degree > limit || minutes >= 60000u ||
        (degree == limit && (minutes || s[nd+5u] != '0'))) return 0;
    if (s[nd+5u] >= '5') ++minutes;
    if (minutes == 60000u) { minutes = 0; ++degree; }
    if (degree > limit || (degree == limit && minutes)) return 0;
    out[0] = (uint8_t)degree; out[1] = (uint8_t)(minutes >> 8);
    out[2] = (uint8_t)minutes; out[3] = s[nd+6u];
    return 1;
}

int aprs_gps_decode(uint8_t source, uint8_t flags, const uint8_t position[19], struct aprs_input *out)
{
    unsigned i;
    uint8_t *bytes = (uint8_t *)out;
    for (i = 0; i < sizeof *out; ++i) bytes[i] = 0;
    /* Stock FFF2271D: source 0 = disabled, 3 = manual; live sources use
     * FFF6D17A => 14D00 bit 5. Stock expires that bit in FFF6DF65. */
    if ((source != 1 && source != 2) || !(flags & 0x20u)) return 0;
    if (!coordinate(position, 2, 90, 'N', 'S', out->record) ||
        !coordinate(position + 9, 3, 180, 'E', 'W', out->record + 4)) return 0;
    /* Normalized packet input, not writes to stock GPS RAM. These fields
     * express validated live provenance to the existing packet encoder. */
    out->state = 3; out->mode = 2;
    /* Unknown altitude: existing encoder omits negative/out-of-range /A=.
     * Never borrow the manual setting's altitude for a live receiver fix. */
    for (i = 8; i < 12; ++i) out->record[i] = 0xffu;
    return 1;
}

int aprs_gps_snapshot(struct aprs_input *out, aprs_gps_read8 read8)
{
    uint8_t position[19], source = read8(0x13909u), flags = read8(0x14d00u);
    unsigned i;
    for (i = 0; i < 19; ++i) position[i] = read8(0x14d0fu + i);
    for (i = 0; i < 19; ++i) if (position[i] != read8(0x14d0fu + i)) return 0;
    if (source != read8(0x13909u) || flags != read8(0x14d00u)) return 0;
    return aprs_gps_decode(source, flags, position, out);
}
