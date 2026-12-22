/* MAIN-side composer for the APRS draw list. Pure; no device access. */
#include "aprs_adl_build.h"
#include "panel_layout.h"

void adl_begin(struct adl_builder *b, uint8_t *record, unsigned screen)
{
    unsigned i;
    for (i = 0; i < ADL_SIZE; ++i) record[i] = 0;
    b->record = record;
    b->length = 0;
    b->overflow = 0;
    record[2] = ADL_VERSION;
    record[3] = (uint8_t)screen;
}

static uint8_t *room(struct adl_builder *b, unsigned bytes)
{
    uint8_t *at;
    if (b->overflow || bytes > ADL_MAX_OPS - b->length) {
        b->overflow = 1;
        return 0;
    }
    at = b->record + ADL_HEADER + b->length;
    b->length += bytes;
    return at;
}

static void xy(uint8_t *at, unsigned op, unsigned x, unsigned y)
{
    at[0] = (uint8_t)op;
    at[1] = (uint8_t)x;
    at[2] = (uint8_t)(x >> 8);
    at[3] = (uint8_t)y;
}

void adl_rect(struct adl_builder *b, unsigned op, unsigned x, unsigned y, unsigned w, unsigned h)
{
    uint8_t *at = room(b, ADL_RECT_BYTES);
    if (!at) return;
    xy(at, op, x, y);
    at[4] = (uint8_t)w;
    at[5] = (uint8_t)(w >> 8);
    at[6] = (uint8_t)h;
}

void adl_text(struct adl_builder *b, unsigned x, unsigned y, unsigned w, unsigned style, const char *text)
{
    unsigned n = 0, i;
    uint8_t *at;
    while (n < ADL_TEXT_MAX && text[n]) ++n;
    while (n && text[n - 1] == ' ') --n;
    if (!n) return;
    at = room(b, ADL_TEXT_BYTES + n);
    if (!at) return;
    xy(at, ADL_TEXT, x, y);
    at[4] = (uint8_t)w;
    at[5] = (uint8_t)(w >> 8);
    at[6] = (uint8_t)style;
    at[7] = (uint8_t)n;
    for (i = 0; i < n; ++i)
        at[ADL_TEXT_BYTES + i] = (uint8_t)(text[i] >= ' ' && text[i] <= '~' ? text[i] : '?');
}

void adl_row(struct adl_builder *b, unsigned x, unsigned y, unsigned style, unsigned row, unsigned skip)
{
    uint8_t *at = room(b, ADL_ROW_BYTES);
    if (!at) return;
    xy(at, ADL_ROW, x, y);
    at[4] = (uint8_t)style;
    at[5] = (uint8_t)row;
    at[6] = (uint8_t)skip;
}

void adl_circle(struct adl_builder *b, unsigned x, unsigned y, unsigned r)
{
    uint8_t *at = room(b, ADL_CIRCLE_BYTES);
    if (!at) return;
    xy(at, ADL_CIRCLE, x, y);
    at[4] = (uint8_t)r;
}

int adl_end(struct adl_builder *b, unsigned seq)
{
    uint16_t crc;
    uint8_t *r = b->record;
    if (b->overflow) {
        r[0] = r[1] = 0;
        return 0;
    }
    r[4] = (uint8_t)seq;
    r[5] = (uint8_t)b->length;
    crc = adl_crc(r, b->length);
    r[6] = (uint8_t)crc;
    r[7] = (uint8_t)(crc >> 8);
    r[0] = ADL_MAGIC0;
    r[1] = ADL_MAGIC1;
    return 1;
}

/* ---- Version-page panel ------------------------------------------------- */

static const uint8_t *page_line(const uint8_t *page, unsigned row)
{
    return page + PANEL_HEADER + row * PANEL_COLS;
}

int adl_panel(const uint8_t *page, uint8_t *record)
{
    static const char *const actions[] = {"OK", "Menu", "Apply"};
    struct adl_builder b;
    unsigned kind = ui_panel_kind(page), action = page[5] & PANEL_ACTION_MASK, row, i;
    const unsigned body = PANEL_FONT;
    record[0] = 0;          /* rejected pages never leave an older list behind */
    if (!kind) return 0;
    for (row = 0; row < 7; ++row) {
        if (row == 1) continue;
        for (i = 0; i < PANEL_COLS; ++i)
            if (page_line(page, row)[i] < 32 || page_line(page, row)[i] > 126) return 0;
    }
    adl_begin(&b, record, ADL_SCREEN_PANEL);
    adl_rect(&b, ADL_CLEAR, 0, 0, PANEL_CONTENT_WIDTH, 128);
    adl_rect(&b, ADL_CLEAR, PANEL_CONTENT_WIDTH, 0, 320 - PANEL_CONTENT_WIDTH, 14);
    adl_row(&b, 8, 4, body, 0, 0);
    adl_rect(&b, ADL_FILL, 4, 18, PANEL_CONTENT_WIDTH - 8, 1);
    if (kind == PANEL_LIST) {
        /* Lists use rows 2..6: five items, no help row; the on-screen OK and
         * the rail's Back say what the keys do. The last row stops short of
         * the OK button. */
        for (i = 0; i < 5; ++i) {
            const uint8_t *text = page_line(page, i + 2);
            unsigned y = 24 + 17 * i, w = i == 4 ? 217 : PANEL_CONTENT_WIDTH - 8;
            unsigned selected = text[0] == '>';
            if (selected) adl_rect(&b, ADL_FILL, 4, y - 2, w, 16);
            else if (text[2] != ' ') adl_rect(&b, ADL_FILL, 4, y + 14, w, 1);
            adl_row(&b, 8, y, ADL_STYLE(body, 0, selected), i + 2, 2);
        }
    } else {
        /* Same order and geometry as the 1.25 head painter (head_panel.c). */
        for (i = 0; i < 4; ++i) {
            unsigned y = 25 + 19 * i, inverted = 0;
            if (kind == PANEL_EDITOR && i == 0) {
                adl_rect(&b, ADL_CLEAR, 4, y - 2, PANEL_CONTENT_WIDTH - 8, 17);
                adl_rect(&b, ADL_FILL, 4, y + 14, PANEL_CONTENT_WIDTH - 8, 1);
            }
            if (kind == PANEL_EDITOR && i == 1) {
                y -= 5;          /* the cursor belongs with its field */
                inverted = 1;    /* its origin pixel sits on the field's underline */
            }
            adl_row(&b, kind == PANEL_DETAIL ? 12 : 8, y, ADL_STYLE(body, 0, inverted), i + 2, 0);
        }
        adl_rect(&b, ADL_FILL, 4, 106, 214, 1);
        adl_row(&b, 8, 112, body, 6, 0);
    }
    if (action) {
        adl_rect(&b, ADL_FILL, 225, 99, 54, 26);
        adl_text(&b, 233, 106, 320 - 233, ADL_STYLE(body, 0, 1), actions[(action >> 3) - 1]);
    }
    return adl_end(&b, 0);
}

/* ---- Home APRS side ----------------------------------------------------- */

static unsigned put(char *out, unsigned at, const char *text)
{
    while (*text && at < APRS_VIEW_COLS) out[at++] = *text++;
    out[at] = 0;
    return at;
}

static unsigned number(char *out, unsigned at, uint32_t value)
{
    char digits[10];
    unsigned n = 0;
    do { digits[n++] = (char)('0' + value % 10u); value /= 10u; } while (value);
    while (n && at < APRS_VIEW_COLS) out[at++] = digits[--n];
    out[at] = 0;
    return at;
}

static unsigned age(char *out, unsigned at, uint32_t seconds)
{
    const char *unit = "s";
    if (seconds >= 86400u) { seconds /= 86400u; unit = "d"; }
    else if (seconds >= 3600u) { seconds /= 3600u; unit = "h"; }
    else if (seconds >= 60u) { seconds /= 60u; unit = "m"; }
    return put(out, number(out, at, seconds), unit);
}

/* Stock fonts with full printable ASCII (tools/headsim survey): 8 is 16 px
 * proportional, 5 is 12 px proportional, 12 is the 6 px fixed body font. */
#define ADL_FONT_LARGE 8u
#define ADL_FONT_MEDIUM 5u

static const char *const compass8[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
/* sin(i * 11.25 degrees) * 64 for i = 0..8 */
static const uint8_t sine64[] = {0, 12, 24, 36, 45, 53, 59, 63, 64};

static int sine(unsigned step)
{
    step &= 31u;
    if (step <= 8u) return sine64[step];
    if (step <= 16u) return sine64[16u - step];
    if (step <= 24u) return -sine64[step - 16u];
    return -sine64[32u - step];
}

int adl_home(const struct adl_side *s, uint8_t *record, unsigned seq)
{
    struct adl_builder b;
    char line[APRS_VIEW_COLS + 1];
    const unsigned x0 = ADL_SIDE_X(s->side), w = ADL_SIDE_W(s->side);
    const unsigned top = ADL_SIDE_TOP, h = ADL_SIDE_HEIGHT;
    const unsigned cx = x0 + w - 24u, cy = 54u, r = 20u;
    unsigned i, maxr = 50u;
    adl_begin(&b, record, ADL_SCREEN_HOME);
    adl_rect(&b, ADL_CLEAR, x0, top, w, h);

    if (s->event == ADL_EVENT_HEARD) {
        adl_text(&b, x0, 32, w, ADL_STYLE(ADL_FONT_LARGE, 1, 0), "Beacon heard");
        adl_text(&b, x0, 55, w, ADL_STYLE(12, 1, 0), s->heard_by[0] ? "digipeated by" : "repeated on the air");
        if (s->heard_by[0]) adl_text(&b, x0, 68, w, ADL_STYLE(ADL_FONT_MEDIUM, 1, 0), s->heard_by);
        put(line, age(line, 0, s->heard_age_s), " ago");
        adl_text(&b, x0, 86, w, ADL_STYLE(12, 1, 0), line);
        adl_rect(&b, ADL_XOR, x0, 30, w, 19);   /* title line only: calm in a car */
        return adl_end(&b, seq);
    }

    if (s->event == ADL_EVENT_MESSAGE) {
        adl_text(&b, x0, 32, w, ADL_STYLE(ADL_FONT_LARGE, 1, 0), "Message");
        adl_text(&b, x0, 55, w, ADL_STYLE(ADL_FONT_MEDIUM, 1, 0), s->heard_by);
        adl_text(&b, x0 + 2u, 74, w - 4u, ADL_STYLE(12, 0, 0), s->warn_text);
        adl_text(&b, x0, 90, w, ADL_STYLE(12, 1, 0), "MENU > APRS > Messages");
        adl_rect(&b, ADL_XOR, x0, 30, w, 19);
        return adl_end(&b, seq);
    }

    if (s->warn) {
        adl_rect(&b, ADL_FILL, x0, top, w, 13);
        adl_text(&b, x0 + 2u, top + 2u, w - 4u, ADL_STYLE(12, 0, 1), s->warn_text);
    } else {
        adl_text(&b, x0 + 2u, top + 2u, w - 4u, ADL_STYLE(12, 0, 0), s->status);
    }

    if (s->station_count) {
        const struct aprs_view_station *n = &s->stations[0];
        adl_text(&b, x0 + 2u, 33, w - 50u, ADL_STYLE(ADL_FONT_LARGE, 0, 0), n->call);
        if (n->has_range) {
            unsigned at = put(line, 0, n->bearing_deg < 360u ? compass8[((n->bearing_deg + 22u) / 45u) % 8u] : "");
            if (at) at = put(line, at, " ");
            if (n->range_tenths < 1000u)
                at = put(line, number(line, put(line, number(line, at, n->range_tenths / 10u), "."),
                                      n->range_tenths % 10u), n->km ? " km" : " mi");
            else
                at = put(line, number(line, at, n->range_tenths / 10u), n->km ? " km" : " mi");
        } else {
            put(line, 0, "no position");
        }
        adl_text(&b, x0 + 2u, 52, w - 50u, ADL_STYLE(ADL_FONT_MEDIUM, 0, 0), line);
        i = put(line, age(line, 0, n->age_s), " ago");
        if (s->packets > 1u) put(line, number(line, put(line, i, "  "), s->packets), " pkts");
        adl_text(&b, x0 + 2u, 67, w - 50u, ADL_STYLE(12, 0, 0), line);
    } else {
        unsigned font=s->channel_name[11] ? 12 : ADL_FONT_LARGE;
        adl_text(&b, x0 + 2u, 36, w - 50u, ADL_STYLE(font, 0, 0),
                 s->channel_name[0] ? s->channel_name : "No stations");
        adl_text(&b, x0 + 2u, 56, w - 50u, ADL_STYLE(12, 0, 0),
                 s->rx_running ? "Listening" : "Waiting for RX");
    }
    i = put(line, number(line, 0, s->heard), " heard");
    if (s->unread) put(line, number(line, put(line, i, "   "), s->unread), s->unread == 1u ? " message" : " messages");
    adl_text(&b, x0 + 2u, 81, w - 4u, ADL_STYLE(12, 0, 0), line);
    adl_text(&b, x0 + 2u, 93, w - 4u, ADL_STYLE(12, 0, 0), s->detail);

    /* Compass: you in the middle, north up, stations scaled to the farthest. */
    adl_circle(&b, cx, cy, r);
    adl_rect(&b, ADL_FILL, cx - 1u, cy - 1u, 3, 3);
    adl_text(&b, cx - 2u, cy - r + 3u, 8, ADL_STYLE(0, 0, 0), "N");
    for (i = 0; i < s->station_count && i < ADL_SIDE_STATIONS; ++i)
        if (s->stations[i].has_range && s->stations[i].range_tenths > maxr)
            maxr = s->stations[i].range_tenths;
    for (i = s->station_count < ADL_SIDE_STATIONS ? s->station_count : ADL_SIDE_STATIONS; i-- > 0;) {
        const struct aprs_view_station *st = &s->stations[i];
        unsigned step, rr;
        int dx, dy;
        if (!st->has_range || st->bearing_deg >= 360u) continue;
        step = (st->bearing_deg * 32u + 180u) / 360u;
        rr = 4u + 13u * st->range_tenths / maxr;
        dx = sine(step) * (int)rr / 64;
        dy = -sine(step + 8u) * (int)rr / 64;
        adl_rect(&b, ADL_FILL, (unsigned)((int)cx + dx - 2), (unsigned)((int)cy + dy - 2), 4, 4);
        if (i) adl_rect(&b, ADL_CLEAR, (unsigned)((int)cx + dx - 1), (unsigned)((int)cy + dy - 1), 2, 2);
    }
    /* New station: a bar behind its callsign, clear of the compass. */
    if (s->event == ADL_EVENT_STATION && s->station_count) adl_rect(&b, ADL_XOR, x0, 31, w - 46u, 18);
    return adl_end(&b, seq);
}

/* ---- About (stock Version page) ----------------------------------------- */

int adl_about(const struct adl_about *a, uint8_t *record)
{
    struct adl_builder b;
    char line[APRS_VIEW_COLS + 1];
    unsigned at;
    uint32_t up = a->uptime_s;
    adl_begin(&b, record, ADL_SCREEN_PANEL);
    adl_rect(&b, ADL_CLEAR, 0, 0, PANEL_CONTENT_WIDTH, 128);
    adl_rect(&b, ADL_CLEAR, PANEL_CONTENT_WIDTH, 0, 320 - PANEL_CONTENT_WIDTH, 14); /* stock page counter */
    /* A little broadcast tower: three wave arcs over a mast. */
    adl_circle(&b, 34, 46, 9);
    adl_circle(&b, 34, 46, 17);
    adl_circle(&b, 34, 46, 25);
    adl_rect(&b, ADL_CLEAR, 8, 47, 53, 26);
    adl_rect(&b, ADL_CLEAR, 30, 34, 9, 13);
    adl_rect(&b, ADL_FILL, 32, 42, 5, 5);
    adl_rect(&b, ADL_FILL, 33, 47, 3, 52);
    adl_rect(&b, ADL_FILL, 22, 99, 25, 3);
    /* Who and what. */
    adl_text(&b, 72, 8, 205, ADL_STYLE(ADL_FONT_LARGE, 0, 0), a->call[0] ? a->call : "ID-5100");
    adl_text(&b, 72, 27, 205, ADL_STYLE(ADL_FONT_MEDIUM, 0, 0), a->armed ? "APRS on the air" : "APRS listening");
    adl_rect(&b, ADL_FILL, 72, 43, 200, 1);
    at = put(line, put(line, put(line, 0, a->release), "   "), a->commit);
    (void)at;
    adl_text(&b, 72, 50, 205, ADL_STYLE(12, 0, 0), line);
    put(line, number(line, put(line, number(line, 0, a->heard), " heard   "), a->sent), " sent");
    adl_text(&b, 72, 64, 205, ADL_STYLE(12, 0, 0), line);
    at = put(line, 0, "up ");
    if (up >= 86400u) at = put(line, number(line, at, up / 86400u), "d ");
    at = put(line, number(line, at, up / 3600u % 24u), "h ");
    at = put(line, number(line, at, up / 60u % 60u), "m   head ");
    put(line, at, a->head);
    adl_text(&b, 72, 78, 205, ADL_STYLE(12, 0, 0), line);
    put(line, put(line, 0, "73 de "), a->call[0] ? a->call : "the bench");
    adl_rect(&b, ADL_FILL, 72, 98, 200, 17);
    adl_text(&b, 72, 101, 200, ADL_STYLE(ADL_FONT_MEDIUM, 1, 1), line);
    return adl_end(&b, 0);
}

/* ---- Main APRS page ----------------------------------------------------- */

static void button(struct adl_builder *b, unsigned y, unsigned filled, unsigned focus,
                   const char *top, const char *bottom)
{
    const unsigned x = ADL_BUTTON_X, w = ADL_BUTTON_W, h = ADL_BUTTON_H;
    if (focus) {                  /* a ring one pixel outside the button */
        adl_rect(b, ADL_FILL, x - 2u, y - 2u, w + 4u, h + 4u);
        adl_rect(b, ADL_CLEAR, x - 1u, y - 1u, w + 2u, h + 2u);
    }
    adl_rect(b, ADL_FILL, x, y, w, h);
    if (!filled) adl_rect(b, ADL_CLEAR, x + 2u, y + 2u, w - 4u, h - 4u);
    if (bottom[0]) {
        adl_text(b, x, y + 3u, w, ADL_STYLE(12, 1, filled), top);
        adl_text(b, x, y + 15u, w, ADL_STYLE(12, 1, filled), bottom);
    } else {
        adl_text(b, x, y + 9u, w, ADL_STYLE(12, 1, filled), top);
    }
}

int adl_main(const uint8_t *page, const struct adl_buttons *s, uint8_t *record)
{
    static const char *const beacon[] = {"BEACON", "SENT", "QUEUED", "WAIT"};
    struct adl_builder b;
    unsigned i, row;
    record[0] = 0;
    if (ui_panel_kind(page) != PANEL_LIST) return 0;
    for (row = 0; row < 7; ++row) {
        if (row == 1) continue;
        for (i = 0; i < PANEL_COLS; ++i)
            if (page_line(page, row)[i] < 32 || page_line(page, row)[i] > 126) return 0;
    }
    adl_begin(&b, record, ADL_SCREEN_PANEL);
    adl_rect(&b, ADL_CLEAR, 0, 0, PANEL_CONTENT_WIDTH, 128);
    adl_rect(&b, ADL_CLEAR, PANEL_CONTENT_WIDTH, 0, 320 - PANEL_CONTENT_WIDTH, 14);
    /* Last Heard: title and five stations, ruled off from the TX controls. */
    adl_row(&b, 8, 4, PANEL_FONT, 0, 0);
    adl_rect(&b, ADL_FILL, 4, 18, ADL_LIST_W, 1);
    adl_rect(&b, ADL_FILL, ADL_BUTTON_X - 5u, 4, 1, 120);
    for (i = 0; i < 5; ++i) {
        const uint8_t *text = page_line(page, i + 2);
        unsigned y = 24 + 17 * i, selected = text[0] == '>';
        if (selected) adl_rect(&b, ADL_FILL, 4, y - 2, ADL_LIST_W, 16);
        else if (text[2] != ' ') adl_rect(&b, ADL_FILL, 4, y + 14, ADL_LIST_W, 1);
        adl_row(&b, 8, y, ADL_STYLE(PANEL_FONT, 0, selected), i + 2, 2);
    }
    if (s->beacon_state == ADL_BEACON_RX_ONLY) {
        const char *tips[] = {"RX ONLY", s->owner ? "B dial" : "A dial", "Channel",
                              s->owner ? "A dial" : "B dial", "List"};
        if (s->owner>1) {
            adl_text(&b,ADL_BUTTON_X,43,ADL_BUTTON_W,ADL_STYLE(12,1,0),"APRS");
            adl_text(&b,ADL_BUTTON_X,57,ADL_BUTTON_W,ADL_STYLE(12,1,0),"OFF");
            return adl_end(&b,0);
        }
        static const uint8_t y[] = {13,43,57,87,101};
        for (i=0; i<5; ++i)
            adl_text(&b,ADL_BUTTON_X,y[i],ADL_BUTTON_W,ADL_STYLE(12,1,0),tips[i]);
        return adl_end(&b,0);
    }
    /* Auto latches: outlined off, filled on with the countdown. */
    button(&b, ADL_AUTO_Y, s->auto_state == ADL_AUTO_ON, s->focus == 1,
           s->auto_state == ADL_AUTO_FAULT ? "FAULT" : "AUTO",
           s->auto_state == ADL_AUTO_ON ? s->count : s->auto_state == ADL_AUTO_FAULT ? "re-arm" : "off");
    for (i = 0; i < 2; ++i)
        adl_text(&b, ADL_BUTTON_X, 56u + 14u * i, ADL_BUTTON_W, ADL_STYLE(12, 1, 0), s->info[i]);
    /* Beacon: filled when ready, an outline after a press. */
    button(&b, ADL_BEACON_Y, s->beacon_state == ADL_BEACON_READY, s->focus == 2,
           beacon[s->beacon_state < 4u ? s->beacon_state : 3u], "");
    return adl_end(&b, 0);
}
