#ifndef APRS_EDITOR_H
#define APRS_EDITOR_H
#include "../settings/preferences.h"
#include "aprs_geo.h"
#define APRS_EDITOR_ADDR 0x1cc00u
#define APRS_EDITOR_MAGIC 0x45444931u
/* EDITOR_STATUS is the Monitor page; EDITOR_DETAILS shows the dashboard counters. */
enum { EDITOR_STATUS,EDITOR_ACTIONS,EDITOR_SETTINGS,EDITOR_VALUE,EDITOR_HEARD,EDITOR_HEARD_DETAIL,EDITOR_DETAILS };
/* Menu rows, in display order. */
enum { ACTION_SEND,ACTION_AUTO,ACTION_HEARD,ACTION_DETAILS,ACTION_SETUP,ACTION_BACK,ACTION_COUNT };
enum { EDITOR_MENU,EDITOR_QUICK,EDITOR_BACK };
enum { EDITOR_NONE,EDITOR_SEND,EDITOR_ARM,EDITOR_DISARM,EDITOR_APPLY,EDITOR_SAVE,EDITOR_REVERT };
struct aprs_editor {
    uint32_t magic;
    struct aprs_preferences before;
    uint8_t page,selected,field,cursor,last_dial[2],dial_valid,displayed_auto;
    uint8_t heard_count;
    char text[25],notice[27];
};
void aprs_editor_init(struct aprs_editor *);
unsigned aprs_editor_key(struct aprs_editor *,unsigned key,struct aprs_preferences *);
void aprs_editor_dial(struct aprs_editor *,unsigned dial,int delta,struct aprs_preferences *);
/* armed: 0 off, 1 AUTO armed, 2 Beacon Now pending, 3 latched fault (ARM clears). */
void aprs_editor_render(struct aprs_editor *,const struct aprs_preferences *,unsigned armed,unsigned status,uint8_t *page);
void aprs_editor_notice(struct aprs_editor *,const char *);
#define APRS_HEARD_ADDR 0x1cd00u
#define APRS_HEARD_CAPACITY 12u
struct aprs_heard_entry {
    uint32_t time_ms;
    char call[10];
    char packet[27];
    uint16_t length, packets;
    uint8_t has_position;
    struct aprs_coordinate position;
};
struct aprs_heard {
    uint32_t read_index;
    unsigned count;
    struct aprs_heard_entry detail;
    struct aprs_heard_entry entries[APRS_HEARD_CAPACITY];
};
/* Returns 0 when the frame is rejected, 1 for a new station, 2 for a repeat. */
int aprs_heard_add(struct aprs_heard *, const uint8_t *, unsigned, uint32_t);
/* Our own frame heard on the air (we never hear ourselves while keyed, so it
 * was repeated): returns 1 when the source matches call/ssid. digi[10] gets the
 * last named path entry with the has-been-repeated bit, skipping WIDEn-style
 * aliases, or "" when the path is untraced. */
int aprs_heard_own(const uint8_t *frame, unsigned length, const char *call, unsigned ssid, char digi[10]);
void aprs_heard_render(struct aprs_editor *, const struct aprs_heard *, uint32_t,
                       const struct aprs_coordinate *, uint8_t *);
#endif
