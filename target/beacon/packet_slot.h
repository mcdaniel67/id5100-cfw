#ifndef BEACON_PACKET_SLOT_H
#define BEACON_PACKET_SLOT_H
#include "../aprs_packet.h"
#define APRS_SLOT_ADDR 0x1c480u
#define APRS_SLOT_MAGIC 0x504b5431u
#define APRS_SLOT_PACKED 0x1c500u
#define APRS_SLOT_FRAME 0x1c600u
struct aprs_packet_slot {
    uint32_t magic, staged_pass;
    uint16_t symbols;
    uint8_t frame_len, manual;
    struct aprs_input input;
    uint8_t manual_policy, checksum_hi, checksum_lo;
};
#endif
