/* Live receiver adapter. 13909 is GPS SOURCE, not receiver fix state. */
#ifndef ID5100_APRS_GPS_H
#define ID5100_APRS_GPS_H
#include "aprs_packet.h"
typedef uint8_t (*aprs_gps_read8)(uint32_t address);
int aprs_gps_decode(uint8_t source, uint8_t flags, const uint8_t position[19], struct aprs_input *out);
int aprs_gps_snapshot(struct aprs_input *out, aprs_gps_read8 read8);
#endif
