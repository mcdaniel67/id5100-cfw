#ifndef APRS_GEO_H
#define APRS_GEO_H
#include "../aprs_packet.h"

struct aprs_coordinate {
    int32_t latitude, longitude; /* Signed thousandths of an arcminute. */
};

/* What one APRS information field says about its sender. */
enum { APRS_MIC_NONE, APRS_MIC_OFF_DUTY, APRS_MIC_EMERGENCY = 8, APRS_MIC_CUSTOM0 = 9 };
struct aprs_report {
    struct aprs_coordinate position;
    uint16_t course;       /* 1..360, 0 unknown */
    uint16_t speed_knots;
    uint8_t has_position, weather;
    uint8_t mic;           /* 1..7 standard M0..M6, 8 emergency, 9..15 custom C0..C6 */
    uint8_t text, text_length; /* Mic-E comment within the payload */
};
/* Mic-E data type identifiers: current, old, and the two Rev 0 codes. */
static inline int aprs_mic_type(unsigned c)
{
    return c == '`' || c == '\'' || c == 0x1cu || c == 0x1du;
}
/* destination: the six shifted AX.25 address bytes. Returns has_position.
 * Ambiguous Mic-E positions are refused, but keep course, speed and status. */
int aprs_geo_report(const uint8_t *destination, const uint8_t *payload, unsigned length,
                    struct aprs_report *);
/* Object (;) or item ()) report: its name, whether it is live, and the report.
 * text/text_length then locate the comment. Returns 0 without a position. */
int aprs_geo_object(const uint8_t *payload, unsigned length, char name[10], unsigned *live,
                    struct aprs_report *);
/* Ground speed in knots between two nearby fixes `ms` apart; *course 1..360.
 * Returns -1 when the step is implausible. */
int aprs_geo_speed(const struct aprs_coordinate *from, const struct aprs_coordinate *to,
                   uint32_t ms, unsigned *course);
void aprs_geo_offset(unsigned bearing, unsigned radius, int *x, int *y);
int aprs_geo_position(const uint8_t *payload, unsigned length, struct aprs_coordinate *);
void aprs_geo_from_fix(const struct aprs_input *, struct aprs_coordinate *);
void aprs_geo_range(const struct aprs_coordinate *from, const struct aprs_coordinate *to,
                    unsigned *tenths_km, unsigned *bearing_deg);
#endif
