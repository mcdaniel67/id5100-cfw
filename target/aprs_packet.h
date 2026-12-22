#ifndef APRS_PACKET_H
#define APRS_PACKET_H
#include <stdint.h>
#define APRS_FRAME_MAX 128u
#define APRS_SYMBOL_MAX 1600u
#define APRS_PACKED_MAX (APRS_SYMBOL_MAX / 8u)
/* No hardware access: the caller supplies a stable snapshot. */
struct aprs_input {
    uint8_t state, mode, age_slot, age_hi, age_lo;
    uint8_t record[12], configured[12];
};
struct aprs_call { char call[7]; uint8_t ssid; };
struct aprs_config {
    struct aprs_call source, destination, path[2];
    char comment[25];
    uint8_t path_count, table, symbol, no_fix_manual;
};
struct aprs_packet {
    uint16_t frame_len, symbol_count;
    uint8_t verdict, manual;
    uint8_t frame[APRS_FRAME_MAX], packed[APRS_PACKED_MAX];
};
enum { APRS_ALLOWED = 0, APRS_BAD_CONTAINER = 1, APRS_NO_FIX = 2,
       APRS_MANUAL_MISMATCH = 3, APRS_BAD_CONFIG = 4, APRS_PACKET_FULL = 5,
       APRS_UNSTABLE = 6 };
uint16_t aprs_crc16(const uint8_t *data, unsigned n);
unsigned aprs_position_verdict(const struct aprs_input *, unsigned manual_policy, unsigned *manual);
int aprs_config_valid(const struct aprs_config *);
/* A configured station has a valid source call that is not the NOCALL placeholder. */
int aprs_call_configured(const struct aprs_call *);
int aprs_config_configured(const struct aprs_config *);
void aprs_config_default(struct aprs_config *c);
/* Blocked no-fix/manual cases may contain a preview; only return 1/verdict 0
 * authorizes use. Invalid containers/configs contain no frame. */
int aprs_packet_build(const struct aprs_input *in, const struct aprs_config *c,
                      struct aprs_packet *out);
/* The same with a course/speed extension ("088/036") after the symbol:
 * course 1..360, knots 1..999. Anything else builds the plain frame. */
int aprs_packet_build_moving(const struct aprs_input *in, const struct aprs_config *c,
                             unsigned course, unsigned knots, struct aprs_packet *out);
/* UI frame with the station's destination and path, `source` (validated by the
 * caller) and an arbitrary info field. Returns 1 with verdict APRS_ALLOWED. */
int aprs_info_frame_build(const struct aprs_config *c, const struct aprs_call *source,
                          const uint8_t *info, unsigned info_len, struct aprs_packet *out);
#endif
