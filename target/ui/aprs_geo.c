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

/* Offset of the coordinates for a plain position report, 0 for other types. */
static unsigned position_offset(const uint8_t *p, unsigned n)
{
    unsigned offset;
    if (!n) return 0;
    offset = p[0] == '!' || p[0] == '=' ? 1u : p[0] == '/' || p[0] == '@' ? 8u : 0u;
    return n > offset ? offset : 0u;
}

static int coordinates(const uint8_t *p, unsigned n, struct aprs_coordinate *out)
{
    unsigned i, y = 0, x = 0, lat, lon;
    if (!n) return 0;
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

int aprs_geo_position(const uint8_t *p, unsigned n, struct aprs_coordinate *out)
{
    unsigned offset = position_offset(p, n);
    return offset && coordinates(p + offset, n - offset, out);
}

/* APRS 1.01 chapter 10. Latitude, the message bits and the hemisphere flags
 * ride in the destination address; the rest is offset by 28. */
static void mic_e(const uint8_t *destination, const uint8_t *p, unsigned n, struct aprs_report *r)
{
    unsigned digit[6], high = 0, custom = 0, standard = 0, bits = 0, ambiguous = 0, i;
    unsigned degrees, minutes, hundredths, speed, course, end;
    if (n < 9u) return;
    for (i = 0; i < 6u; ++i) {
        unsigned c = destination[i] >> 1;
        if (destination[i] & 1u) return;
        if (c >= '0' && c <= '9') digit[i] = c - '0';
        else if (c >= 'P' && c <= 'Y') digit[i] = c - 'P';
        else if (i < 3u && c >= 'A' && c <= 'J') digit[i] = c - 'A';
        else if (c == 'L' || c == 'Z' || (i < 3u && c == 'K')) { digit[i] = 0; ambiguous = 1; }
        else return;
        if (c >= 'P') high |= 1u << i;
        if (i < 3u) {
            bits <<= 1;
            if (c >= 'P') { standard = 1; bits |= 1u; }
            else if (c >= 'A' && c <= 'K') { custom = 1; bits |= 1u; }
        }
    }
    for (i = 1; i < 7u; ++i) if (p[i] < 28u || p[i] > 127u) return;
    if (p[7] < '!' || p[7] > '~' || !table_id(p[8])) return;
    /* Mixed standard and custom bits have no defined meaning. */
    if (!(standard && custom))
        r->mic = (uint8_t)(!bits ? APRS_MIC_EMERGENCY :
                           (custom ? APRS_MIC_CUSTOM0 : APRS_MIC_OFF_DUTY) + 7u - bits);
    r->weather = p[7] == '_';

    speed = (p[4] - 28u) * 10u + (p[5] - 28u) / 10u;
    course = (p[5] - 28u) % 10u * 100u + p[6] - 28u;
    if (speed >= 800u) speed -= 800u;
    if (course >= 400u) course -= 400u;
    if (course <= 360u) {
        r->speed_knots = (uint16_t)speed;
        r->course = (uint16_t)course;
    }

    /* Free text: drop the radio type byte, its suffix and an altitude. */
    i = 9u;
    end = n;
    while (end > i && (p[end-1] == '\r' || p[end-1] == '\n' || p[end-1] == ' ')) --end;
    if (i < end) {
        unsigned type = p[i];
        if (type == ' ' || type == '>' || type == ']' || type == '`' || type == '\'') ++i;
        if ((type == '`' || type == '\'') && end >= i + 2u) end -= 2u;
        else if ((type == '>' || type == ']') && end > i &&
                 (p[end-1] == '=' || p[end-1] == '^' || p[end-1] == '&')) --end;
    }
    if (end >= i + 4u && p[i+3] == '}') i += 4u;
    r->text = (uint8_t)i;
    r->text_length = (uint8_t)(end - i > 255u ? 255u : end - i);

    if (ambiguous) return;
    degrees = p[1] - 28u + (high & 16u ? 100u : 0u);
    if (degrees >= 180u && degrees <= 189u) degrees -= 80u;
    else if (degrees >= 190u) degrees -= 190u;
    minutes = p[2] - 28u;
    if (minutes >= 60u) minutes -= 60u;
    hundredths = p[3] - 28u;
    if (minutes >= 60u || digit[2] >= 6u) return;
    i = (digit[0] * 10u + digit[1]) * 60000u + (digit[2] * 10u + digit[3]) * 1000u +
        (digit[4] * 10u + digit[5]) * 10u;
    if (i > 5400000u) return;
    r->position.latitude = high & 8u ? (int32_t)i : -(int32_t)i;
    i = degrees * 60000u + minutes * 1000u + hundredths * 10u;
    r->position.longitude = high & 32u ? -(int32_t)i : (int32_t)i;
    r->has_position = 1;
}

static int three(const uint8_t *s)
{
    if (s[0] < '0' || s[0] > '9' || s[1] < '0' || s[1] > '9' || s[2] < '0' || s[2] > '9') return -1;
    return (s[0] - '0') * 100 + (s[1] - '0') * 10 + s[2] - '0';
}

static int body(const uint8_t *, unsigned, struct aprs_report *);
int aprs_geo_report(const uint8_t *destination, const uint8_t *p, unsigned n, struct aprs_report *r)
{
    unsigned i;
    for (i = 0; i < sizeof *r; ++i) ((uint8_t *)r)[i] = 0;
    if (!n) return 0;
    if (aprs_mic_type(p[0])) {
        mic_e(destination, p, n, r);
        return r->has_position;
    }
    i = position_offset(p, n);
    return i && body(p + i, n - i, r);
}

int aprs_geo_object(const uint8_t *p, unsigned n, char name[10], unsigned *live, struct aprs_report *r)
{
    unsigned i, end, at, size;
    for (i = 0; i < sizeof *r; ++i) ((uint8_t *)r)[i] = 0;
    if (n < 5u) return 0;
    if (p[0] == ';') {
        if (n < 18u || (p[10] != '*' && p[10] != '_')) return 0;
        end = 10u;
        at = 18u;                   /* flag and a seven-byte timestamp */
    } else if (p[0] == ')') {
        for (end = 1; end < n && end <= 10u && p[end] != '!' && p[end] != '_'; ++end) {}
        if (end < 4u || end > 10u || end >= n) return 0;
        at = end + 1u;
    } else return 0;
    *live = p[end] != '_';
    while (end > 1u && p[end-1] == ' ') --end;
    if (end == 1u) return 0;
    for (i = 1; i < end; ++i) {
        if (p[i] < ' ' || p[i] > '~') return 0;
        name[i-1] = (char)p[i];
    }
    for (--i; i < 10u; ++i) name[i] = 0;
    if (n <= at || !body(p + at, n - at, r)) return 0;
    size = at + (p[at] >= '0' && p[at] <= '9' ? 19u : 13u);
    if (r->weather) size = n;       /* readings, not a comment */
    else if (size + 7u <= n && p[size] >= '0' && p[size] <= '9' && p[size+3] == '/') size += 7u;
    while (size < n && p[size] == ' ') ++size;
    if (size > 255u) size = n = 255u;
    r->text = (uint8_t)size;
    r->text_length = (uint8_t)(n - size > 255u ? 255u : n - size);
    return 1;
}

/* Coordinates, symbol and the course/speed that follows them. */
static int body(const uint8_t *p, unsigned n, struct aprs_report *r)
{
    unsigned i;
    if (!coordinates(p, n, &r->position)) return 0;
    r->has_position = 1;
    if (p[0] >= '0' && p[0] <= '9') {
        r->weather = p[18] == '_';
        if (!r->weather && n >= 26u && p[22] == '/') {
            int course = three(p + 19), speed = three(p + 23);
            if (course >= 0 && course <= 360 && speed >= 0) {
                r->course = (uint16_t)course;
                r->speed_knots = (uint16_t)speed;
            }
        }
        return 1;
    }
    r->weather = p[9] == '_';
    /* csT: course/speed unless it is a range, or altitude from a GGA fix. */
    if (!r->weather && n >= 13u && p[10] >= '!' && p[10] <= 'z' && p[11] >= '!' && p[11] <= '{' &&
        p[12] >= '!' && p[12] <= '~' && ((p[12] - 33u) & 0x18u) != 0x10u) {
        uint32_t knots = 65536u; /* 1.08^s in Q16; s <= 90 stays within 32 bits */
        for (i = p[11] - 33u; i; --i) knots += (knots * 2u + 12u) / 25u;
        r->speed_knots = (uint16_t)((knots - 65536u + 32768u) >> 16);
        r->course = (uint16_t)((p[10] - 33u) * 4u);
        if (!r->course) r->course = 360u;
    }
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

/* North up. Radius in display pixels (0..50). */
void aprs_geo_offset(unsigned bearing, unsigned radius, int *x, int *y)
{
    int32_t s, c;
    int angle = (int)(bearing % 360u);
    if (angle > 180) angle -= 360;
    sine_cosine(angle * 1000000, &s, &c);
    *x = (s * (int)radius + (1 << 23)) >> 24;
    *y = (-c * (int)radius + (1 << 23)) >> 24;
}

int aprs_geo_speed(const struct aprs_coordinate *from, const struct aprs_coordinate *to,
                   uint32_t ms, unsigned *course)
{
    int32_t north = to->latitude - from->latitude, east = to->longitude - from->longitude;
    int32_t sine, cosine, angle;
    uint32_t distance;
    *course = 360u;
    if (east > 10800000) east -= 21600000;
    if (east < -10800000) east += 21600000;
    /* One unit is a thousandth of a nautical mile of latitude. */
    if (ms < 1000u || ms > 60000u || north > 20000 || north < -20000 ||
        east > 100000 || east < -100000) return -1;
    sine_cosine(to->latitude * 50 / 3, &sine, &cosine);
    east = product(east * 64, cosine) / 64;
    distance = root((uint64_t)((uint32_t)(north * north)) + multiply_unsigned(magnitude(east), magnitude(east)));
    if (!distance) return 0;
    angle = heading(east * 4096 / 16, north * 4096 / 16);
    if (angle < 0) angle += 360000000;
    angle = (angle + 500000) / 1000000;
    *course = angle ? (unsigned)angle : 360u;
    distance = (distance * 3600u + ms / 2u) / ms;
    return distance > 600u ? -1 : (int)distance;
}
