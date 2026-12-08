#include "aprs_geo.h"

static int uncompressed_axis(const uint8_t *s, unsigned degrees, unsigned limit,
                             unsigned positive, unsigned negative, int32_t *out)
{
    unsigned degree = 0, minutes, i;
    for (i = 0; i < degrees; ++i) {
        if (s[i] < '0' || s[i] > '9') return 0;
        degree = degree * 10u + s[i] - '0';
    }
    s += degrees;
    if (s[2] != '.' || (s[5] != positive && s[5] != negative)) return 0;
    minutes = 0;
    for (i = 0; i < 5; ++i) {
        if (i == 2) continue;
        /* Ambiguous positions are deliberately excluded from range. */
        if (s[i] < '0' || s[i] > '9') return 0;
        minutes = minutes * 10u + s[i] - '0';
    }
    if (minutes >= 6000u || degree > limit || (degree == limit && minutes)) return 0;
    *out = (int32_t)(degree * 60000u + minutes * 10u);
    if (s[5] == negative) *out = -*out;
    return 1;
}

static int table_id(unsigned c)
{
    return c == '/' || c == '\\' || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9');
}

static unsigned compressed_minutes(unsigned value, unsigned divisor)
{
    /* Split off whole degrees to keep the fractional math within 32 bits. */
    unsigned remainder = value % divisor;
    unsigned hundredths = (remainder * 6000u + divisor / 2u) / divisor;
    return value / divisor * 60000u + hundredths * 10u;
}

int aprs_geo_position(const uint8_t *p, unsigned n, struct aprs_coordinate *out)
{
    unsigned offset, i, y = 0, x = 0, lat, lon;
    if (!n) return 0;
    switch (p[0]) {
    case '!': case '=': offset = 1; break;
    case '/': case '@': offset = 8; break;
    default: return 0;
    }
    if (n <= offset) return 0;
    p += offset;
    n -= offset;
    /* Uncompressed starts with DDMM.mm; compressed starts with a table ID. */
    if (p[0] >= '0' && p[0] <= '9') {
        if (n < 19 || !table_id(p[8]) || p[18] < '!' || p[18] > '~') return 0;
        return uncompressed_axis(p, 2, 90, 'N', 'S', &out->latitude) &&
               uncompressed_axis(p + 9, 3, 180, 'E', 'W', &out->longitude);
    }
    if (n < 13 || !(table_id(p[0]) || (p[0] >= 'a' && p[0] <= 'j')) || p[9] < '!' || p[9] > '~') return 0;
    for (i = 0; i < 4; ++i) {
        if (p[1+i] < 33 || p[1+i] > 123 || p[5+i] < 33 || p[5+i] > 123) return 0;
        y = y * 91u + p[1+i] - 33u;
        x = x * 91u + p[5+i] - 33u;
    }
    if (y > 180u * 380926u || x > 360u * 190463u) return 0;
    lat = compressed_minutes(y, 380926u);
    lon = compressed_minutes(x, 190463u);
    out->latitude = 5400000 - (int32_t)lat;
    out->longitude = (int32_t)lon - 10800000;
    return 1;
}

void aprs_geo_from_fix(const struct aprs_input *fix, struct aprs_coordinate *out)
{
    const uint8_t *r = fix->record;
    out->latitude = r[0] * 60000 + (r[1] << 8 | r[2]);
    out->longitude = r[4] * 60000 + (r[5] << 8 | r[6]);
    if (r[3] == 'S') out->latitude = -out->latitude;
    if (r[7] == 'W') out->longitude = -out->longitude;
}

/* Integer CORDIC. Angles are microdegrees and sine/cosine use Q24. */
static const int32_t angles[] = {
    45000000, 26565051, 14036243, 7125016, 3576334, 1789911, 895174,
    447614, 223811, 111906, 55953, 27976, 13988, 6994, 3497, 1749,
    874, 437, 219, 109, 55, 27, 14, 7, 3, 2, 1
};

static void sine_cosine(int32_t angle, int32_t *sine, int32_t *cosine)
{
    int32_t x = 10188014, y = 0; /* CORDIC gain correction in Q24. */
    unsigned i;
    if (angle > 90000000) { angle -= 180000000; x = -x; }
    if (angle < -90000000) { angle += 180000000; x = -x; }
    for (i = 0; i < sizeof angles / sizeof angles[0]; ++i) {
        int32_t prior = x;
        if (angle >= 0) { x -= y >> i; y += prior >> i; angle -= angles[i]; }
        else { x += y >> i; y -= prior >> i; angle += angles[i]; }
    }
    *sine = y;
    *cosine = x;
}

/* RX610's freestanding link has no 64-bit multiply runtime helper. */
static uint64_t multiply_unsigned(uint32_t a, uint32_t b)
{
    uint32_t low_a = a & 0xffffu, low_b = b & 0xffffu;
    uint32_t high_a = a >> 16, high_b = b >> 16;
    return ((uint64_t)(high_a * high_b) << 32) +
           ((uint64_t)(high_a * low_b) << 16) +
           ((uint64_t)(low_a * high_b) << 16) + low_a * low_b;
}

static uint32_t magnitude(int32_t n)
{
    return n < 0 ? (uint32_t)-n : (uint32_t)n;
}

static int32_t product(int32_t a, int32_t b)
{
    int32_t scaled = (int32_t)(multiply_unsigned(magnitude(a), magnitude(b)) >> 24);
    return (a < 0) != (b < 0) ? -scaled : scaled;
}

static int32_t heading(int32_t y, int32_t x)
{
    int32_t angle = 0;
    unsigned i;
    if (!x && !y) return 0;
    if (x < 0) {
        angle = y < 0 ? -180000000 : 180000000;
        x = -x;
        y = -y;
    }
    for (i = 0; y && i < sizeof angles / sizeof angles[0]; ++i) {
        int32_t prior = x;
        if (y > 0) { x += y >> i; y -= prior >> i; angle += angles[i]; }
        else { x -= y >> i; y += prior >> i; angle -= angles[i]; }
    }
    return angle;
}

static uint32_t root(uint64_t value)
{
    uint64_t result = 0, bit = (uint64_t)1 << 62;
    for (; bit; bit >>= 2) {
        if (value >= result + bit) { value -= result + bit; result = (result >> 1) + bit; }
        else result >>= 1;
    }
    return (uint32_t)result;
}

void aprs_geo_range(const struct aprs_coordinate *from, const struct aprs_coordinate *to,
                    unsigned *tenths_km, unsigned *bearing_deg)
{
    int32_t s1, c1, s2, c2, sd, cd, east, north, dot, distance, bearing;
    int32_t delta = to->longitude - from->longitude;
    *tenths_km = 0;
    *bearing_deg = 360; /* Bearing undefined at coincident or antipodal points. */
    if (delta > 10800000) delta -= 21600000;
    if (delta < -10800000) delta += 21600000;
    if (!delta && from->latitude == to->latitude) return;
    sine_cosine(from->latitude * 50 / 3, &s1, &c1);
    sine_cosine(to->latitude * 50 / 3, &s2, &c2);
    sine_cosine(delta * 50 / 3, &sd, &cd);
    east = product(c2, sd);
    north = product(c1, s2) - product(product(s1, c2), cd);
    dot = product(s1, s2) + product(product(c1, c2), cd);
    distance = heading((int32_t)root(multiply_unsigned(magnitude(east), magnitude(east)) +
        multiply_unsigned(magnitude(north), magnitude(north))), dot);
    {
        unsigned millidegrees = (unsigned)(distance + 500) / 1000u;
        *tenths_km = (millidegrees * 11119u + millidegrees / 2u + 5000u) / 10000u;
    }
    if (east > -64 && east < 64 && north > -64 && north < 64) return;
    bearing = heading(east, north);
    if (bearing < 0) bearing += 360000000;
    *bearing_deg = ((unsigned)(bearing + 500000) / 1000000u) % 360u;
}
