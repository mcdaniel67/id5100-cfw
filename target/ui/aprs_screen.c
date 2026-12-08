#include "aprs_screen.h"

#define FIRST_ROW_Y 40u
#define ROW_HEIGHT 16u
#define NAV_X 273u
#define UP_Y 40u
#define DOWN_Y 73u
#define NAV_H 29u
#define BACK_Y 106u
#define HEADER_BYTES 16u
#define ROW_BYTES 14u
#define PACKET_AT (HEADER_BYTES + APRS_SCREEN_ROWS * ROW_BYTES)
#define CRC_AT (APRS_SCREEN_WIRE_SIZE - 2u)

static uint16_t get16(const uint8_t *p) { return (uint16_t)((unsigned)p[0] << 8 | p[1]); }
static void put16(uint8_t *p, unsigned value) { p[0] = (uint8_t)(value >> 8); p[1] = (uint8_t)value; }

static uint16_t crc(const uint8_t *p)
{
    uint16_t value = 0xffffu;
    unsigned i, bit;
    for (i = 0; i < CRC_AT; ++i) {
        value ^= (uint16_t)((unsigned)p[i] << 8);
        for (bit = 0; bit < 8; ++bit)
            value = (uint16_t)(((unsigned)value << 1) ^ ((value & 0x8000u) ? 0x1021u : 0u));
    }
    return value;
}

static unsigned least(unsigned a, unsigned b) { return a < b ? a : b; }

static unsigned last_first(unsigned total)
{
    return total > APRS_SCREEN_ROWS ? total - APRS_SCREEN_ROWS : 0;
}

static void copy_text(char *dst, const char *src, unsigned length)
{
    unsigned i;
    for (i = 0; i + 1u < length && src[i]; ++i)
        dst[i] = src[i] >= ' ' && src[i] <= '~' ? src[i] : '?';
    for (; i < length; ++i) dst[i] = 0;
}

static int text_valid(const char *text, unsigned length)
{
    unsigned i = 0;
    while (i < length && text[i] >= ' ' && text[i] <= '~') ++i;
    if (i == length || text[i]) return 0;
    while (++i < length)
        if (text[i]) return 0;
    return 1;
}

static void station_row(struct aprs_screen_row *row, const struct aprs_heard_entry *entry,
                        uint32_t now)
{
    uint32_t age = (now - entry->time_ms) / 1000u;
    copy_text(row->call, entry->call, sizeof row->call);
    row->age = (uint16_t)least(age, 65535u);
    row->packets = entry->packets;
}

void aprs_screen_snapshot(struct aprs_screen_page *page, const struct aprs_screen_state *state,
                          const struct aprs_heard *heard, const struct aprs_view_input *input,
                          const struct aprs_view *view, uint32_t revision)
{
    unsigned i;
    *page = (struct aprs_screen_page){0};
    page->revision = revision;
    page->status = view->state;
    page->gps = !!input->gps_valid;
    page->rx = input->rx_valid && !input->rx_fault && input->rx_state == 1;
    page->total = (uint8_t)least(heard->count, APRS_HEARD_CAPACITY);
    page->first = (uint8_t)least(state->first, last_first(page->total));
    if (state->detail_open) {
        page->mode = APRS_SCREEN_DETAIL;
        page->count = 1;
        station_row(&page->rows[0], &state->detail, input->now_ms);
        copy_text(page->packet, state->detail.packet, sizeof page->packet);
        return;
    }
    page->count = (uint8_t)least(page->total - page->first, APRS_SCREEN_ROWS);
    for (i = 0; i < page->count; ++i)
        station_row(&page->rows[i], &heard->entries[page->first + i], input->now_ms);
}

static int same_call(const char *a, const char *b)
{
    unsigned i;
    for (i = 0; i < APRS_VIEW_CALL; ++i) {
        if (a[i] != b[i]) return 0;
        if (!a[i]) return 1;
    }
    return 0;
}

unsigned aprs_screen_step(struct aprs_screen_state *state, const struct aprs_screen_page *page,
                          const struct aprs_screen_event *event, const struct aprs_heard *heard)
{
    unsigned index;
    if (!page->revision || event->revision != page->revision ||
        !!state->detail_open != (page->mode == APRS_SCREEN_DETAIL)) return APRS_SCREEN_IGNORED;
    if (event->action == APRS_SCREEN_BACK) {
        if (!state->detail_open) return APRS_SCREEN_EXIT;
        state->detail_open = 0;
        return APRS_SCREEN_CHANGED;
    }
    if (state->detail_open) return APRS_SCREEN_IGNORED;
    switch (event->action) {
    case APRS_SCREEN_UP:
        if (!page->first) return APRS_SCREEN_IGNORED;
        state->first = (uint8_t)(page->first - 1u);
        break;
    case APRS_SCREEN_DOWN:
        if (page->first >= last_first(page->total)) return APRS_SCREEN_IGNORED;
        state->first = (uint8_t)(page->first + 1u);
        break;
    case APRS_SCREEN_STATION:
        if (event->row >= page->count || event->row >= APRS_SCREEN_ROWS) return APRS_SCREEN_IGNORED;
        index = page->first + event->row;
        if (index >= least(heard->count, APRS_HEARD_CAPACITY) ||
            !same_call(heard->entries[index].call, page->rows[event->row].call))
            return APRS_SCREEN_IGNORED;
        state->detail = heard->entries[index];
        state->detail_open = 1;
        break;
    default:
        return APRS_SCREEN_IGNORED;
    }
    return APRS_SCREEN_CHANGED;
}

static int page_valid(const struct aprs_screen_page *page)
{
    unsigned i;
    if (!page->revision || page->mode > APRS_SCREEN_DETAIL || page->status > VIEW_MANUAL ||
        page->gps > 1 || page->rx > 1 || page->total > APRS_HEARD_CAPACITY ||
        page->first > last_first(page->total) ||
        page->count != (page->mode == APRS_SCREEN_DETAIL ? 1u :
                        least(page->total - page->first, APRS_SCREEN_ROWS)) ||
        !text_valid(page->packet, sizeof page->packet) ||
        (page->mode == APRS_SCREEN_LIST && page->packet[0])) return 0;
    for (i = 0; i < APRS_SCREEN_ROWS; ++i) {
        const struct aprs_screen_row *row = &page->rows[i];
        if (!text_valid(row->call, sizeof row->call) || !!row->call[0] != (i < page->count) ||
            (i >= page->count && (row->age || row->packets))) return 0;
    }
    return 1;
}

int aprs_screen_encode(const struct aprs_screen_page *page, uint8_t wire[APRS_SCREEN_WIRE_SIZE])
{
    unsigned i, c;
    if (!page_valid(page)) return 0;
    wire[0] = 'A'; wire[1] = 'P'; wire[2] = 'R'; wire[3] = 'S';
    wire[4] = 1; wire[5] = APRS_SCREEN_WIRE_SIZE;
    wire[6] = page->mode; wire[7] = page->status;
    wire[8] = (uint8_t)(page->gps | page->rx << 1);
    wire[9] = page->first; wire[10] = page->total; wire[11] = page->count;
    put16(wire + 12, page->revision >> 16);
    put16(wire + 14, page->revision);
    for (i = 0; i < APRS_SCREEN_ROWS; ++i) {
        uint8_t *p = wire + HEADER_BYTES + i * ROW_BYTES;
        for (c = 0; c < APRS_VIEW_CALL; ++c) p[c] = (uint8_t)page->rows[i].call[c];
        put16(p + 10, page->rows[i].age);
        put16(p + 12, page->rows[i].packets);
    }
    for (i = 0; i < sizeof page->packet; ++i) wire[PACKET_AT + i] = (uint8_t)page->packet[i];
    put16(wire + CRC_AT, crc(wire));
    return 1;
}

int aprs_screen_decode(struct aprs_screen_page *page, const uint8_t *wire, unsigned size)
{
    struct aprs_screen_page candidate = {0};
    unsigned i, c;
    if (!wire || size != APRS_SCREEN_WIRE_SIZE || wire[0] != 'A' || wire[1] != 'P' ||
        wire[2] != 'R' || wire[3] != 'S' || wire[4] != 1 || wire[5] != size ||
        wire[8] > 3 || crc(wire) != get16(wire + CRC_AT)) return 0;
    candidate.mode = wire[6]; candidate.status = wire[7];
    candidate.gps = wire[8] & 1u; candidate.rx = wire[8] >> 1;
    candidate.first = wire[9]; candidate.total = wire[10]; candidate.count = wire[11];
    candidate.revision = (uint32_t)get16(wire + 12) << 16 | get16(wire + 14);
    for (i = 0; i < APRS_SCREEN_ROWS; ++i) {
        const uint8_t *p = wire + HEADER_BYTES + i * ROW_BYTES;
        for (c = 0; c < APRS_VIEW_CALL; ++c) candidate.rows[i].call[c] = (char)p[c];
        candidate.rows[i].age = get16(p + 10);
        candidate.rows[i].packets = get16(p + 12);
    }
    for (i = 0; i < sizeof candidate.packet; ++i) candidate.packet[i] = (char)wire[PACKET_AT + i];
    if (!page_valid(&candidate)) return 0;
    *page = candidate;
    return 1;
}

static unsigned digits(char *out, unsigned value)
{
    char reverse[5];
    unsigned size = 0, i;
    do {
        reverse[size++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value);
    for (i = 0; i < size; ++i) out[i] = reverse[size - i - 1u];
    out[size] = 0;
    return size;
}

static void age_text(char *out, unsigned age)
{
    unsigned n;
    char unit = 's';
    if (age >= 3600u) { age /= 3600u; unit = 'h'; }
    else if (age >= 60u) { age /= 60u; unit = 'm'; }
    n = digits(out, age);
    out[n] = unit;
    out[n + 1u] = 0;
}

static void draw_page(const struct aprs_screen_page *p, const struct aprs_screen_draw *draw)
{
    static const char *const labels[] = {"WAIT", "OFF", "GPS WAIT", "ARMED", "TX", "FAULT", "BEACON"};
    void *ctx = draw->context;
    char number[7];
    unsigned i;
    draw->rect(ctx, 0, 0, APRS_SCREEN_WIDTH, APRS_SCREEN_HEIGHT, SCREEN_BG);
    draw->rect(ctx, 0, 0, APRS_SCREEN_WIDTH, 22, SCREEN_HEADER);
    draw->text(ctx, 8, 6, SCREEN_TEXT, "APRS");
    draw->text(ctx, 63, 6, p->gps ? SCREEN_ACCENT : SCREEN_MUTED, p->gps ? "GPS FIX" : "GPS WAIT");
    draw->text(ctx, 145, 6, p->rx ? SCREEN_ACCENT : SCREEN_MUTED, p->rx ? "RX ON" : "RX OFF");
    draw->text(ctx, 233, 6, p->status == VIEW_FAULT ? SCREEN_ALERT : SCREEN_TEXT, labels[p->status]);
    draw->rect(ctx, 0, BACK_Y, APRS_SCREEN_WIDTH, 22, SCREEN_HEADER);
    draw->text(ctx, 8, BACK_Y + 6u, SCREEN_TEXT, "Back");
    if (p->mode == APRS_SCREEN_DETAIL) {
        draw->text(ctx, 8, 28, SCREEN_ACCENT, p->rows[0].call);
        draw->text(ctx, 8, 46, SCREEN_TEXT, "Age");
        age_text(number, p->rows[0].age);
        draw->text(ctx, 52, 46, SCREEN_TEXT, number);
        draw->text(ctx, 130, 46, SCREEN_TEXT, "Packets");
        digits(number, p->rows[0].packets);
        draw->text(ctx, 201, 46, SCREEN_TEXT, number);
        draw->text(ctx, 8, 70, SCREEN_MUTED, p->packet);
        return;
    }
    draw->text(ctx, 8, 27, SCREEN_TEXT, "Last Heard");
    draw->text(ctx, 175, 27, SCREEN_MUTED, "Age");
    draw->text(ctx, 221, 27, SCREEN_MUTED, "Pkts");
    if (!p->count) draw->text(ctx, 8, 55, SCREEN_MUTED, "No stations heard");
    for (i = 0; i < p->count; ++i) {
        unsigned y = FIRST_ROW_Y + i * ROW_HEIGHT;
        draw->rect(ctx, 0, y, NAV_X - 3u, ROW_HEIGHT - 1u, SCREEN_ROW);
        draw->text(ctx, 8, y + 3u, SCREEN_TEXT, p->rows[i].call);
        age_text(number, p->rows[i].age);
        draw->text(ctx, 175, y + 3u, SCREEN_MUTED, number);
        digits(number, p->rows[i].packets);
        draw->text(ctx, 221, y + 3u, SCREEN_MUTED, number);
    }
    draw->rect(ctx, NAV_X, UP_Y, 44, NAV_H, SCREEN_HEADER);
    draw->rect(ctx, NAV_X, DOWN_Y, 44, NAV_H, SCREEN_HEADER);
    draw->text(ctx, NAV_X + 8u, UP_Y + 9u, p->first ? SCREEN_TEXT : SCREEN_MUTED, "Up");
    draw->text(ctx, NAV_X + 5u, DOWN_Y + 9u,
               p->first < last_first(p->total) ? SCREEN_TEXT : SCREEN_MUTED, "Down");
}

int aprs_screen_dispatch(unsigned screen_class, const uint8_t *wire, unsigned size,
                         const struct aprs_screen_draw *draw, struct aprs_screen_page *display)
{
    struct aprs_screen_page next;
    /* A touch delivered from inside a paint callback must see no active page. */
    display->revision = 0;
    if (screen_class != APRS_SCREEN_CLASS || !aprs_screen_decode(&next, wire, size)) {
        draw->stock(draw->context);
        return 0;
    }
    draw_page(&next, draw);
    *display = next;
    return 1;
}

struct aprs_screen_event aprs_screen_touch(const struct aprs_screen_page *p, unsigned x, unsigned y)
{
    struct aprs_screen_event hit = {p->revision, APRS_SCREEN_NONE, 0};
    unsigned row;
    if (!p->revision || x >= APRS_SCREEN_WIDTH || y >= APRS_SCREEN_HEIGHT) return hit;
    if (y >= BACK_Y && x < 72u) hit.action = APRS_SCREEN_BACK;
    else if (p->mode == APRS_SCREEN_LIST) {
        if (x >= NAV_X && x < NAV_X + 44u) {
            if (p->first && y >= UP_Y && y < UP_Y + NAV_H) hit.action = APRS_SCREEN_UP;
            if (p->first < last_first(p->total) && y >= DOWN_Y && y < DOWN_Y + NAV_H)
                hit.action = APRS_SCREEN_DOWN;
        } else if (x < NAV_X - 3u && y >= FIRST_ROW_Y && y < BACK_Y) {
            row = (y - FIRST_ROW_Y) / ROW_HEIGHT;
            if (row < p->count && (y - FIRST_ROW_Y) % ROW_HEIGHT < ROW_HEIGHT - 1u) {
                hit.action = APRS_SCREEN_STATION;
                hit.row = (uint8_t)row;
            }
        }
    }
    return hit;
}
