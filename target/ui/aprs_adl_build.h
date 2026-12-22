/* MAIN-side composer for the APRS draw list (aprs_adl.h). Pure functions over
 * caller buffers; no device access. */
#ifndef ID5100_APRS_ADL_BUILD_H
#define ID5100_APRS_ADL_BUILD_H

#include "aprs_adl.h"
#include "aprs_view.h"

struct adl_builder {
    uint8_t *record;
    unsigned length;
    uint8_t overflow;
};

void adl_begin(struct adl_builder *, uint8_t *record, unsigned screen);
void adl_rect(struct adl_builder *, unsigned op, unsigned x, unsigned y, unsigned w, unsigned h);
void adl_text(struct adl_builder *, unsigned x, unsigned y, unsigned w, unsigned style, const char *text);
void adl_row(struct adl_builder *, unsigned x, unsigned y, unsigned style, unsigned row, unsigned skip);
void adl_circle(struct adl_builder *, unsigned x, unsigned y, unsigned r);
/* Seal the record. Returns 0 and leaves an invalid magic on overflow. */
int adl_end(struct adl_builder *, unsigned seq);

/* Version-page panel: the same pixels the 1.25 head painter drew from the
 * tagged format-9 page, now described by MAIN. Returns 0 when the page is not
 * a valid tagged layout, in which case the head keeps the stock painter. */
int adl_panel(const uint8_t *page, uint8_t *record);

/* Main APRS page: Last Heard list from page rows 0 and 2..6 on the left,
 * Auto and Beacon buttons on the right. The buttons sit on the stock Version
 * touch zones that report 1D:0A (top right) and 1D:0C (bottom right). */
enum { ADL_AUTO_OFF, ADL_AUTO_ON, ADL_AUTO_FAULT };
enum { ADL_BEACON_READY, ADL_BEACON_SENT, ADL_BEACON_QUEUED, ADL_BEACON_WAIT, ADL_BEACON_RX_ONLY };
struct adl_buttons {
    uint8_t auto_state, beacon_state, owner;
    uint8_t focus;                /* 0 none, 1 Auto, 2 Beacon */
    char count[6];                /* next beacon under AUTO while on, e.g. "2:15" */
    char info[2][10];             /* between the buttons */
};
#define ADL_BUTTON_X 224u
#define ADL_BUTTON_W 56u
#define ADL_AUTO_Y 18u
#define ADL_BEACON_Y 98u
#define ADL_BUTTON_H 28u
#define ADL_LIST_W 212u
int adl_main(const uint8_t *page, const struct adl_buttons *, uint8_t *record);

/* About: the stock Version page, redrawn with what this radio is running. */
struct adl_about {
    char call[APRS_VIEW_CALL];    /* station callsign with SSID */
    const char *release, *commit; /* target/build_id.h: "2026.12 test", "255343f" */
    char head[5];                 /* "1.26" */
    uint16_t heard, sent;         /* Last Heard stations, beacons sent */
    uint32_t uptime_s;
    uint8_t armed;
};
int adl_about(const struct adl_about *, uint8_t *record);

/* Home APRS side. */
#define ADL_SIDE_STATIONS 4u
enum adl_side_event { ADL_EVENT_NONE, ADL_EVENT_STATION, ADL_EVENT_HEARD, ADL_EVENT_MESSAGE };
struct adl_side {
    uint8_t side;                 /* 0 = band A (left half), 1 = band B (right half) */
    uint8_t event;                /* adl_side_event; inverts the half */
    uint8_t warn;                 /* due beacon held by band focus or frequency */
    uint8_t station_count;        /* rows filled in stations[] */
    uint16_t heard;               /* distinct stations in Last Heard */
    char channel_name[17];
    uint8_t rx_running, unread;       /* messages not opened yet */
    char status[APRS_VIEW_COLS + 1];  /* Monitor title row */
    char detail[APRS_VIEW_COLS + 1];  /* Monitor GPS / last TX row */
    char warn_text[APRS_VIEW_COLS + 1]; /* or the start of a new message */
    char heard_by[APRS_VIEW_CALL];    /* digipeater that repeated our beacon, or the sender */
    uint32_t heard_age_s;
    struct aprs_view_station stations[ADL_SIDE_STATIONS]; /* newest first */
    uint16_t packets;             /* packets from stations[0] */
};
int adl_home(const struct adl_side *, uint8_t *record, unsigned seq);

/* Geometry shared with tests and the touch claim. */
#define ADL_SIDE_TOP 19u
#define ADL_SIDE_HEIGHT 89u
#define ADL_SIDE_X(side) ((side) ? 160u : 0u)
#define ADL_SIDE_W(side) ((side) ? 160u : 159u)

#endif
