/* Read-only presentation model. No device access or transmit commands.
 *
 * The model renders the five *content* rows of the proven 9+7x26 MAIN text
 * page. The permanent binding owns the other two rows: row 1 is the title /
 * Back marker that also guards `details_visible`, row 6 is the QUICK command
 * row that `aprs_ui_page` publishes as the authoritative displayed action.
 * Keeping the command out of the model means one writer per row and no
 * "derive the command from rendered text" coupling.
 * Layout, evidence and limits: notes/APRS-UI.md. */
#ifndef ID5100_APRS_VIEW_H
#define ID5100_APRS_VIEW_H
#include <stdint.h>
#define APRS_VIEW_COLS 26u
#define APRS_VIEW_ROWS 5u     /* content rows; page rows 1 and 6 belong to the binding */
#define APRS_VIEW_GRID 7u     /* Maidenhead locator + NUL */
#define APRS_VIEW_CALL 10u    /* callsign + '-' + two SSID digits + NUL */
enum aprs_view_state { VIEW_UNKNOWN, VIEW_OFF, VIEW_GPS, VIEW_ARMED, VIEW_TX, VIEW_FAULT, VIEW_MANUAL };
struct aprs_view_input {
    uint32_t now_ms, next_ms, rx_frames, rx_overruns;
    uint32_t pending_since_ms, last_tx_ms;
    uint8_t pending, wait_reason, manual_pending;
    uint16_t tx_frames, skipped;
    uint8_t runner_valid, armed, phase, fault;
    uint8_t gps_valid, rx_valid, rx_state, rx_fault;
    /* Adapter-provided detail, always NUL-terminated. Both stay empty rather
     * than guess: the locator needs a validated live fix, and the station
     * needs a completed CRC-good frame. The receiver publishes no receive
     * timestamp, so this model never claims a station age. */
    char grid[APRS_VIEW_GRID];
    char station[APRS_VIEW_CALL];
    char tx_band;   /* 'A'/'B' from active settings, 0 when the adapter does not know */
};
/* One Last Heard row for the Monitor layout. `age_s` comes from MAIN's own
 * consumption time of the CRC-good ring, never from the packet. */
#define APRS_VIEW_STATIONS 3u
struct aprs_view_station {
    char call[APRS_VIEW_CALL];
    uint32_t age_s;
    uint16_t range_tenths, bearing_deg; /* tenths of the display unit; valid only with has_range */
    uint8_t has_range, km;              /* km: range is kilometres, else miles */
};
struct aprs_view {
    uint32_t next_seconds;
    uint8_t state, countdown_valid;
    char label[5]; /* fixed-width future home legend; no NUL */
    char rows[APRS_VIEW_ROWS][APRS_VIEW_COLS]; /* no NUL; page adapter owns placement */
};
void aprs_view_build(const struct aprs_view_input *, struct aprs_view *);
/* One station line, cols 0..23: call, age at 10, range at 15, bearing after. */
void aprs_view_station_row(char *row, const struct aprs_view_station *);
/* Tenths of a kilometre to tenths of the display unit. */
static inline uint16_t aprs_view_distance(unsigned tenths_km, unsigned km)
{
    uint32_t v = km ? tenths_km : ((uint32_t)tenths_km * 10000u + 8046u) / 16093u; /* 1 mi = 1.6093 km */
    return (uint16_t)(v > 65535u ? 65535u : v);
}
/* Monitor: the default APRS page. Row 0 state + next/wait, row 1 GPS and last
 * TX (or an RX problem), rows 2..4 the newest stations. Same row contract. */
void aprs_view_monitor(const struct aprs_view_input *, const struct aprs_view_station *,
                       unsigned count, struct aprs_view *);
#endif
