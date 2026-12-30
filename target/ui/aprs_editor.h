#ifndef APRS_EDITOR_H
#define APRS_EDITOR_H
#include "../settings/preferences.h"
#include "aprs_geo.h"
#include "aprs_view.h"
#define APRS_EDITOR_ADDR 0x1cc00u
#define APRS_EDITOR_MAGIC 0x45444931u
/* EDITOR_STATUS is the main APRS page: Last Heard on the left, Auto and
 * Beacon buttons on the right. EDITOR_DETAILS shows the dashboard counters
 * (from Settings). EDITOR_ACTIONS and EDITOR_HEARD are retired page numbers. */
enum { EDITOR_STATUS,EDITOR_ACTIONS,EDITOR_SETTINGS,EDITOR_VALUE,EDITOR_HEARD,EDITOR_HEARD_DETAIL,EDITOR_DETAILS,EDITOR_RADAR,EDITOR_CHANNEL,
    EDITOR_ACTIVITY, EDITOR_WX, EDITOR_NETWORK, EDITOR_NEARBY, EDITOR_MESSAGES };
/* Main page focus order: the two buttons, then heard_count stations. */
enum { MAIN_AUTO,MAIN_SEND,MAIN_STATIONS };
#define MAIN_COUNT(s) (MAIN_STATIONS+(unsigned)(s)->heard_count)
/* Settings rows. */
enum { FIELD_LAST_HEARD=11,FIELD_APPLY,FIELD_SAVE,FIELD_CANCEL,FIELD_STATUS,FIELD_RADAR,FIELD_CHANNEL,
    FIELD_ACTIVITY, FIELD_WX, FIELD_NETWORK, FIELD_NEARBY, FIELD_MESSAGES, FIELD_ORIENTATION, FIELD_ORDER,
    FIELD_SMART,
#ifdef APRS_F_LAYOUT
    FIELD_LAYOUT,
#endif
    FIELD_HOME_KEY, FIELD_COUNT };
#define EDITOR_LIST_ROWS 5u   /* page rows 2..6 */
/* Keys; the two buttons are the main page's touch targets. */
enum { EDITOR_MENU,EDITOR_QUICK,EDITOR_BACK,EDITOR_AUTO_BUTTON,EDITOR_BEACON_BUTTON };
enum { EDITOR_NONE,EDITOR_SEND,EDITOR_ARM,EDITOR_DISARM,EDITOR_APPLY,EDITOR_SAVE,EDITOR_REVERT,EDITOR_SET_CHANNEL,EDITOR_ORIENTATION,EDITOR_ORDER };
struct aprs_editor {
    uint32_t magic;
    struct aprs_preferences before;
    uint8_t page,selected,field,cursor,last_dial[2],dial_valid,displayed_auto;
    uint8_t heard_count;
    uint8_t item, items, heading_up;
    uint8_t zoom, visible, contact, radar_valid, radar_detail, channel, auto_range;
    char text[25],notice[27];
    /* What the Beacon button showed: 'N' send, 'C' cancel a queued beacon,
     * 0 inert (just sent). displayed_auto: 'A' arm, 'D' disarm, 0 inert. */
    uint8_t displayed_beacon;
    uint32_t sent_ms;           /* when Beacon now was accepted, for "SENT" */
    uint8_t nearest, unread;    /* what the List order and Messages rows show */
    uint8_t home_key, shown_channel; /* draft slot, displayed channel + 1 for touch */
    uint16_t home_seen, home_blank; /* bit per preference key, including bit 0 for F-3/5 */
#ifdef APRS_F_LAYOUT
    uint8_t layout[8]; /* draft in f_codec.h format */
#endif
};
#ifdef APRS_F_LAYOUT
typedef char editor_fits_before_watch[sizeof(struct aprs_editor)<=0xa0u ? 1 : -1];
#endif
void aprs_editor_init(struct aprs_editor *);
unsigned aprs_editor_key(struct aprs_editor *,unsigned key,struct aprs_preferences *);
void aprs_editor_dial(struct aprs_editor *,unsigned dial,int delta,struct aprs_preferences *);
/* armed: 0 off, 1 AUTO armed, 2 Beacon Now pending, 3 latched fault (ARM clears). */
void aprs_editor_row(uint8_t *page,unsigned row,const char *text);
void aprs_editor_render(struct aprs_editor *,const struct aprs_preferences *,unsigned armed,unsigned status,uint8_t *page);
void aprs_editor_notice(struct aprs_editor *,const char *);
#define APRS_HEARD_ADDR 0x1cd00u
#define APRS_HEARD_CAPACITY 12u
struct aprs_heard_entry {
    uint32_t time_ms;
    char call[10];
    char packet[27];
    uint8_t motion; /* 255 weather, 1..180 course in two-degree bins */
    uint16_t length:9;
    uint16_t position_at:7;  /* time_ms>>16 of the position, modulo 128 */
    uint16_t packets:15, object:1;
    /* One halfword: the 13 records fill the history region (service/layout.h). */
    uint16_t has_position:1, repeated:1;
    uint16_t mic:4;          /* aprs_report.mic */
    uint16_t speed_knots:10; /* 0 stopped or not reported */
    struct aprs_coordinate position;
};
#define APRS_HEARD_PACKETS_MAX 0x7fffu
#define APRS_HEARD_OBJECTS 4u          /* objects never crowd out the stations */
#define APRS_HEARD_POSITION_MS 1800000u /* a position outlives later packets this long */
struct aprs_heard {
    uint32_t read_index;
    unsigned count;
    struct aprs_heard_entry detail;
    struct aprs_heard_entry entries[APRS_HEARD_CAPACITY];
};
/* Returns 0 when the frame is rejected, 1 for a new station, 2 for a repeat. */
int aprs_heard_add(struct aprs_heard *, const uint8_t *, unsigned, uint32_t);
/* An object or item in the frame becomes an entry of its own, right after the
 * station that sent it; a killed one is removed. Returns as aprs_heard_add. */
int aprs_heard_object(struct aprs_heard *, const uint8_t *, unsigned, uint32_t);
/* Milliseconds since the entry's position arrived (65 s steps once it is older
 * than the entry's last packet). */
uint32_t aprs_heard_position_age(const struct aprs_heard_entry *, uint32_t now);
/* Our own frame heard on the air (we never hear ourselves while keyed, so it
 * was repeated): returns 1 when the source matches call/ssid. digi[10] gets the
 * last named path entry with the has-been-repeated bit, skipping WIDEn-style
 * aliases, or "" when the path is untraced. */
unsigned aprs_last_hop(const uint8_t *,unsigned,char out[10]);
int aprs_heard_own(const uint8_t *frame, unsigned length, const char *call, unsigned ssid, char digi[10]);
/* "55 mph" or "89 km/h"; "" when stopped or not reported. */
void aprs_heard_speed(char out[10], const struct aprs_heard_entry *, unsigned km);
/* Detail page for heard->detail; range in km when km, else miles. */
void aprs_heard_render(struct aprs_editor *, const struct aprs_heard *, uint32_t,
                       const struct aprs_coordinate *, unsigned km, uint8_t *);
#endif
