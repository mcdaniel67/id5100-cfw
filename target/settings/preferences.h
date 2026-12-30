#ifndef APRS_PREFERENCES_H
#define APRS_PREFERENCES_H
#include "../aprs_packet.h"
#define APRS_RECORD_BYTES 128u
#define APRS_PREFS_MIN_INTERVAL 60u
#define APRS_PREFS_MAX_INTERVAL 3600u
struct aprs_preferences {
    struct aprs_config packet;
    /* Bit 0: TX band (receiver remains band A). Bit 1: show km instead of
     * miles. One byte keeps the 64-byte layout the update-entry utility and
     * tools/combined.py read; always use the accessors below. */
    uint8_t band;
    uint16_t interval_s;
};
#define APRS_PREF_TX_B 0x01u
#define APRS_PREF_KM 0x02u
/* APRS mode to go back to after power-up; written by the radio, not a menu setting. */
#define APRS_PREF_RESUME 0x08u
#define APRS_PREF_RESUME_B 0x10u
#define APRS_PREF_RESUME_CHANNEL 5u  /* bits 5-7: channel bits 0-2 */
#define APRS_PREF_RESUME_BITS 0xf8u
/* The whole resume word is 16 bits: the band byte's bits above, then channel bits 3-4 at bits 8-9.
 * The high byte has its own record byte, which was always 0 before banks of more than 8 channels. */
#define APRS_RECORD_RESUME_HIGH 79u
#define APRS_RESUME_WORD(side_b, channel) \
    ((uint16_t)(APRS_PREF_RESUME | ((side_b) ? APRS_PREF_RESUME_B : 0u) | (unsigned)(channel) << APRS_PREF_RESUME_CHANNEL))
#define APRS_ORIGIN_BYTES 11u        /* Hz, offset, three flag bytes: what the side was on before APRS */
#define APRS_PREF_SMART 0x04u   /* SmartBeaconing: speed and turns set the interval */
static inline unsigned aprs_pref_band(const struct aprs_preferences *p) { return p->band & APRS_PREF_TX_B; }
static inline unsigned aprs_pref_km(const struct aprs_preferences *p) { return (p->band & APRS_PREF_KM) != 0; }
static inline unsigned aprs_pref_smart(const struct aprs_preferences *p) { return (p->band & APRS_PREF_SMART) != 0; }
typedef char preferences_wire_size[(sizeof(struct aprs_preferences)==64u)?1:-1];
#define APRS_RECORD_REMOTE 91u         /* record byte: 1 = remote control is always on (MENU > Modchip) */
/* Home APRS soft key: 0 is the original F3 key 5, 1..14 count from F1 key 1. */
#define APRS_RECORD_HOME_KEY 92u
#define APRS_HOME_KEY_MAX 14u
/* The origin travels in the same record, outside the 64-byte structure. */
void aprs_origin_encode(uint8_t record[APRS_RECORD_BYTES], const uint8_t origin[APRS_ORIGIN_BYTES]);
void aprs_origin_decode(const uint8_t record[APRS_RECORD_BYTES], uint8_t origin[APRS_ORIGIN_BYTES]);
void aprs_preferences_default(struct aprs_preferences *);
int aprs_preferences_valid(const struct aprs_preferences *);
int aprs_preferences_equal(const struct aprs_preferences *, const struct aprs_preferences *);
void aprs_preferences_encode(uint8_t out[APRS_RECORD_BYTES], const struct aprs_preferences *, uint32_t seq);
int aprs_preferences_decode(const uint8_t in[APRS_RECORD_BYTES], struct aprs_preferences *, uint32_t *seq);
#endif
