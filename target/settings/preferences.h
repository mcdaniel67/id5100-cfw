#ifndef APRS_PREFERENCES_H
#define APRS_PREFERENCES_H
#include "../aprs_packet.h"
#define APRS_RECORD_BYTES 128u
#define APRS_PREFS_MIN_INTERVAL 60u
#define APRS_PREFS_MAX_INTERVAL 3600u
struct aprs_preferences {
    struct aprs_config packet;
    uint8_t band; /* TX selection; receiver remains band A */
    uint16_t interval_s;
};
typedef char preferences_wire_size[(sizeof(struct aprs_preferences)==64u)?1:-1];
void aprs_preferences_default(struct aprs_preferences *);
int aprs_preferences_valid(const struct aprs_preferences *);
int aprs_preferences_equal(const struct aprs_preferences *, const struct aprs_preferences *);
void aprs_preferences_encode(uint8_t out[APRS_RECORD_BYTES], const struct aprs_preferences *, uint32_t seq);
int aprs_preferences_decode(const uint8_t in[APRS_RECORD_BYTES], struct aprs_preferences *, uint32_t *seq);
#endif
