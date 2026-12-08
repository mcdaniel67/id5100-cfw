#ifndef APRS_GEO_H
#define APRS_GEO_H
#include "../aprs_packet.h"

struct aprs_coordinate {
    int32_t latitude, longitude; /* Signed thousandths of an arcminute. */
};

int aprs_geo_position(const uint8_t *payload, unsigned length, struct aprs_coordinate *);
void aprs_geo_from_fix(const struct aprs_input *, struct aprs_coordinate *);
void aprs_geo_range(const struct aprs_coordinate *from, const struct aprs_coordinate *to,
                    unsigned *tenths_km, unsigned *bearing_deg);
#endif
