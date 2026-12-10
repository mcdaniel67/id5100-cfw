/* Read-only presentation model. No device access or transmit commands. */
#include "aprs_view.h"
#include "../service/runner.h"

static unsigned textn(char *row, unsigned col, const char *s, unsigned max)
{
    unsigned i;
    for (i = 0; i < max && s[i] && col < APRS_VIEW_COLS; ++i) row[col++] = s[i];
    return col;
}
static unsigned text(char *row, unsigned col, const char *s)
{
    return textn(row, col, s, APRS_VIEW_COLS);
}
static unsigned number(char *row, unsigned col, uint32_t n)
{
    char digits[10];
    unsigned used = 0;
    do { digits[used++] = (char)('0' + n % 10u); n /= 10u; } while (n);
    while (used && col < APRS_VIEW_COLS) row[col++] = digits[--used];
    return col;
}
static unsigned count(char *row, unsigned col, uint32_t n)
{
    /* Keep two uint32 counters legible in one row without clipping digits. */
    if (n >= 1000000u) return text(row, number(row, col, n / 1000000u), "M+");
    return number(row, col, n);
}
static unsigned ndigits(uint32_t n)
{
    unsigned d = 1;
    while (n >= 10u) { n /= 10u; ++d; }
    return d;
}
/* Elapsed seconds with a unit. Ages are uint32 modulo milliseconds, so a
 * wrapped or stale stamp saturates through count() instead of eating the row. */
static unsigned age(char *row, unsigned col, uint32_t now_ms, uint32_t then_ms)
{
    return text(row, count(row, col, (now_ms - then_ms) / 1000u), "s");
}
/* Right-align `label`+`s` at the last column when it clears `from`, else the
 * bare string, else nothing. Keeps a callsign visible beside growable counters
 * without ever overwriting them. */
static void tail(char *row, unsigned from, const char *label, const char *s, unsigned smax)
{
    char buf[5 + 1 + APRS_VIEW_CALL];
    unsigned n = 0, i;
    if (label) for (i = 0; label[i] && n + 1 < sizeof buf; ++i) buf[n++] = label[i];
    for (i = 0; i < smax && s[i] && n + 1 < sizeof buf; ++i) buf[n++] = s[i];
    buf[n] = 0;
    if (n && APRS_VIEW_COLS - n > from) {
        for (i = 0; i < n; ++i) row[APRS_VIEW_COLS - n + i] = buf[i];
    } else if (label) {
        tail(row, from, 0, s, smax);
    }
}
static uint8_t view_state(const struct aprs_view_input *in)
{
    if (!in->runner_valid) return VIEW_UNKNOWN;
    if (in->fault || in->phase >= BEACON_PHASE_FAULT || (in->rx_valid && in->rx_fault)) return VIEW_FAULT;
    if (in->phase >= BEACON_PHASE_REQUEST) return VIEW_TX;
    if (in->manual_pending) return VIEW_MANUAL;
    if (!in->armed) return VIEW_OFF;
    return in->gps_valid ? VIEW_ARMED : VIEW_GPS;
}
static void clear(struct aprs_view *v)
{
    unsigned r, c;
    v->next_seconds = 0; v->countdown_valid = 0;
    for (r = 0; r < APRS_VIEW_ROWS; ++r)
        for (c = 0; c < APRS_VIEW_COLS; ++c) v->rows[r][c] = ' ';
}
void aprs_view_build(const struct aprs_view_input *in, struct aprs_view *v)
{
    static const char *const labels[] = { "APRS?", "OFF  ", "GPS  ", "ARMED", "TX   ", "FAULT", "ONCE " };
    static const char *const phases[] = { "IDLE", "KEYING", "ROUTE", "SENDING", "RELEASE", "FAULT" };
    static const char *const faults[] = { "", "KEY", "ROUTE", "TX LOST", "STALL",
                                          "DEADLINE", "ARM", "CLOCK", "RX" };
    static const char *const waits[] = { "", "CHANNEL", "GPS", "WRONG CHANNEL",
                                         "VOICE BUSY", "CLEAR", "RESOURCE", "TX BAND" };
    static const char *const rx[] = { "RX OFF", "RX RUN", "RX BUSY", "RX HOLD", "RX FAULT", "RX TX" };
    unsigned c;
    uint8_t state = view_state(in);
    clear(v);
    v->state = state;
    for (c = 0; c < 5; ++c) v->label[c] = labels[state][c];

    /* row 0: one state sentence; TX phase and fault name included */
    c = text(v->rows[0], 0, "APRS ");
    switch (state) {
    case VIEW_OFF: text(v->rows[0], c, "DISARMED"); break;
    case VIEW_MANUAL: text(v->rows[0], c, "MANUAL / WAIT"); break;
    case VIEW_GPS: text(v->rows[0], c, "ARMED / NO GPS"); break;
    case VIEW_ARMED: text(v->rows[0], c, "ARMED"); break;
    case VIEW_TX:
        c = text(v->rows[0], c, "TX ");
        text(v->rows[0], c, in->phase < 6 ? phases[in->phase] : "?");
        break;
    case VIEW_FAULT:
        c = text(v->rows[0], c, "FAULT ");
        text(v->rows[0], c, in->fault && in->fault < 9 ? faults[in->fault] : "?");
        break;
    default: text(v->rows[0], c, "SERVICE OFFLINE"); break;
    }

    /* row 1: position provenance + locator on the left, receiver state right */
    c = text(v->rows[1], 0, in->gps_valid ? "GPS FIX" : "GPS WAIT");
    if (in->gps_valid && in->grid[0]) {
        c = text(v->rows[1], c, " ");
        c = textn(v->rows[1], c, in->grid, APRS_VIEW_GRID - 1u);
    }
    if (!in->rx_valid) tail(v->rows[1], c, 0, "RX ?", 4);
    else if (in->rx_fault || in->rx_state > 5) tail(v->rows[1], c, 0, "RX FAULT", 8);
    else tail(v->rows[1], c, 0, rx[in->rx_state], 7);

    /* row 2: locally completed bursts and the last one's age - never delivery */
    if (!in->runner_valid) {
        text(v->rows[2], 0, "TX --");
    } else {
        unsigned nd;
        c = text(v->rows[2], 0, "TX ");
        c = number(v->rows[2], c, in->tx_frames);
        if (in->tx_frames && in->last_tx_ms) {
            c = text(v->rows[2], c, "  LAST ");
            c = age(v->rows[2], c, in->now_ms, in->last_tx_ms);
        }
        nd = ndigits(in->skipped);
        if (in->skipped && c + 7u + nd <= APRS_VIEW_COLS) {
            c = text(v->rows[2], c, "  SKIP ");
            number(v->rows[2], c, in->skipped);
        }
    }

    /* row 3: next opportunity, or why a due beacon is still waiting */
    if (in->runner_valid && (in->armed || in->manual_pending) && in->pending && state != VIEW_FAULT && state != VIEW_TX) {
        c = text(v->rows[3], 0, "PEND");
        if (in->wait_reason && in->wait_reason < sizeof waits / sizeof waits[0]) {
            c = text(v->rows[3], c, " ");
            c = text(v->rows[3], c, waits[in->wait_reason]);
        }
        c = text(v->rows[3], c, " ");
        age(v->rows[3], c, in->now_ms, in->pending_since_ms);
    } else if (state == VIEW_ARMED) {
        uint32_t remaining = in->next_ms - in->now_ms;
        /* Deadlines are < 2^31 ms ahead; handle due slots and uint32 wrap.
         * Round up so an upcoming slot never appears due one second early. */
        if ((int32_t)remaining > 0) v->next_seconds = remaining / 1000u + (remaining % 1000u != 0);
        v->countdown_valid = 1;
        c = text(v->rows[3], 0, "NEXT ");
        text(v->rows[3], number(v->rows[3], c, v->next_seconds), "s");
    } else {
        text(v->rows[3], 0, "NEXT --");
    }

    /* row 4: receiver health and the newest CRC-good source callsign */
    c = text(v->rows[4], 0, "RX ");
    if (in->rx_valid) {
        c = count(v->rows[4], c, in->rx_frames);
        c = text(v->rows[4], c, " OV ");
        c = count(v->rows[4], c, in->rx_overruns);
    } else {
        c = text(v->rows[4], c, "--");
    }
    if (in->rx_valid && in->station[0])
        tail(v->rows[4], c, "LAST ", in->station, APRS_VIEW_CALL - 1u);
}

/* Compact elapsed time for the Monitor: 59s, 4m, 3h, 2d. */
static unsigned short_age(char *row, unsigned col, uint32_t seconds)
{
    const char *unit = "s";
    if (seconds >= 86400u) { seconds /= 86400u; unit = "d"; }
    else if (seconds >= 3600u) { seconds /= 3600u; unit = "h"; }
    else if (seconds >= 60u) { seconds /= 60u; unit = "m"; }
    return text(row, number(row, col, seconds), unit);
}
/* Right-align a short string when it clears `from`; otherwise leave the row. */
static void right(char *row, unsigned from, const char *s)
{
    unsigned n = 0, i;
    while (s[n]) ++n;
    if (n && n <= APRS_VIEW_COLS && APRS_VIEW_COLS - n > from)
        for (i = 0; i < n; ++i) row[APRS_VIEW_COLS - n + i] = s[i];
}
void aprs_view_station_row(char *row, const struct aprs_view_station *s)
{
    const char *unit = s->km ? "km" : "mi";
    static const char *const compass[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    unsigned c;
    textn(row, 0, s->call, APRS_VIEW_CALL - 1u);
    short_age(row, 10, s->age_s);
    if (!s->has_range) return;
    if (s->range_tenths < 1000u)
        c = text(row, number(row, text(row, number(row, 15, s->range_tenths / 10u), "."), s->range_tenths % 10u), unit);
    else
        c = text(row, number(row, 15, s->range_tenths / 10u), unit);
    if (s->bearing_deg < 360u)
        text(row, c + 1u, compass[((s->bearing_deg + 22u) / 45u) % 8u]);
}
void aprs_view_monitor(const struct aprs_view_input *in, const struct aprs_view_station *stations,
                       unsigned count, struct aprs_view *v)
{
    static const char *const phases[] = { "IDLE", "KEYING", "ROUTE", "SENDING", "RELEASE", "FAULT" };
    static const char *const faults[] = { "", "KEY", "ROUTE", "TX LOST", "STALL",
                                          "DEADLINE", "ARM", "CLOCK", "RX" };
    static const char *const waits[] = { "", "BUSY", "GPS", "FREQ", "VOICE", "CLEAR", "RX", "TX BAND" };
    static const char *const rx[] = { "RX OFF", "", "", "", "RX FAULT", "" };
    uint8_t state = view_state(in);
    unsigned c, i;
    clear(v);
    v->state = state;

    /* Title: what APRS is doing and, when armed, when or why not yet. */
    switch (state) {
    case VIEW_OFF: c = text(v->rows[0], 0, "APRS OFF"); break;
    case VIEW_MANUAL: c = text(v->rows[0], 0, "BEACON NOW"); break;
    case VIEW_ARMED: case VIEW_GPS: c = text(v->rows[0], 0, "ARMED"); break;
    case VIEW_TX: c = text(v->rows[0], text(v->rows[0], 0, "TX "), in->phase < 6 ? phases[in->phase] : "?"); break;
    case VIEW_FAULT:
        c = text(v->rows[0], text(v->rows[0], 0, "FAULT "), in->fault && in->fault < 9 ? faults[in->fault] :
                 in->rx_valid && in->rx_fault ? "RX" : "?");
        break;
    default: c = text(v->rows[0], 0, "APRS SERVICE OFFLINE"); break;
    }
    if ((state == VIEW_ARMED || state == VIEW_GPS || state == VIEW_MANUAL || state == VIEW_OFF) &&
        (in->tx_band == 'A' || in->tx_band == 'B')) {
        char band[2] = { in->tx_band, 0 };
        c = text(v->rows[0], c + 1u, band);
    }
    if ((state == VIEW_ARMED || state == VIEW_GPS || state == VIEW_MANUAL) && in->pending) {
        c = text(v->rows[0], c + 2u, "WAIT");
        if (in->wait_reason && in->wait_reason < sizeof waits / sizeof waits[0])
            c = text(v->rows[0], c + 1u, waits[in->wait_reason]);
        short_age(v->rows[0], c + 1u, (in->now_ms - in->pending_since_ms) / 1000u);
    } else if (state == VIEW_GPS) {
        text(v->rows[0], c + 2u, "NO GPS");
    } else if (state == VIEW_ARMED) {
        uint32_t remaining = in->next_ms - in->now_ms;
        if ((int32_t)remaining > 0) v->next_seconds = remaining / 1000u + (remaining % 1000u != 0);
        v->countdown_valid = 1;
        c = text(v->rows[0], c + 2u, "NEXT ");
        if (v->next_seconds >= 60u) {
            c = text(v->rows[0], number(v->rows[0], c, v->next_seconds / 60u), ":");
            if (v->next_seconds % 60u < 10u) c = text(v->rows[0], c, "0");
            number(v->rows[0], c, v->next_seconds % 60u);
        } else {
            text(v->rows[0], number(v->rows[0], c, v->next_seconds), "s");
        }
    }

    /* Position on the left; last local TX on the right unless RX needs attention. */
    c = text(v->rows[1], 0, in->gps_valid ? "GPS" : "GPS WAIT");
    if (in->gps_valid) c = in->grid[0] ? textn(v->rows[1], c + 1u, in->grid, APRS_VIEW_GRID - 1u)
                                       : text(v->rows[1], c, " FIX");
    if (!in->rx_valid) right(v->rows[1], c, "RX ?");
    else if (in->rx_fault || in->rx_state > 5) right(v->rows[1], c, "RX FAULT");
    else if (rx[in->rx_state][0]) right(v->rows[1], c, rx[in->rx_state]);
    else if (in->runner_valid && in->tx_frames && in->last_tx_ms) {
        char last[APRS_VIEW_COLS + 1u] = {0};
        unsigned n = short_age(last, text(last, 0, "TX "), (in->now_ms - in->last_tx_ms) / 1000u);
        text(last, n, " ago");
        right(v->rows[1], c, last);
    }

    if (!count) {
        text(v->rows[2], 0, "No stations heard yet");
        return;
    }
    for (i = 0; i < count && i < APRS_VIEW_STATIONS; ++i)
        aprs_view_station_row(v->rows[2 + i], &stations[i]);
}
