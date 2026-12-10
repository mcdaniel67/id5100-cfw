#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "aprs_adl_build.h"
#include "panel_layout.h"
#include "../platform/plat.h"

/* The head executor's acceptance rules (head_adl.c), restated for the host:
 * a record is drawn only if every operation parses inside the declared length.
 * Also collects the horizontal extent each operation can touch. */
struct extent { int lo, hi, ops; };

static int parse(const uint8_t *r, unsigned screen, struct extent *e)
{
    const uint8_t *op, *end;
    unsigned length = r[5];
    e->lo = 1 << 20; e->hi = -1; e->ops = 0;
    if (r[0] != ADL_MAGIC0 || r[1] != ADL_MAGIC1 || r[2] != ADL_VERSION || r[3] != screen ||
        length > ADL_MAX_OPS || (r[6] | r[7] << 8) != adl_crc(r, length)) return 0;
    for (op = r + ADL_HEADER, end = op + length; op < end; ++e->ops) {
        unsigned kind = op[0], x = op[1] | op[2] << 8, left = (unsigned)(end - op), w = 0;
        if (kind >= ADL_CLEAR && kind <= ADL_XOR) {
            if (left < ADL_RECT_BYTES) return 0;
            w = op[4] | op[5] << 8;
            op += ADL_RECT_BYTES;
        } else if (kind == ADL_TEXT) {
            if (left < ADL_TEXT_BYTES || op[7] > ADL_TEXT_MAX || left < ADL_TEXT_BYTES + op[7]) return 0;
            w = op[4] | op[5] << 8;
            if (ADL_ALIGN(op[6]) == 0) {
                /* Widest glyph per stock font, measured by tools/headsim. */
                unsigned font = ADL_FONT(op[6]);
                unsigned widest = font == 12u ? 6u : font == 5u ? 10u : font == 8u ? 14u : font == 0u ? 7u : 14u;
                w = op[7] * widest;
                if ((int)(x + w - 1u) > 318) fprintf(stderr, "wide text font %u len %u at x %u: %.*s\n",
                                                     font, op[7], x, op[7], (const char *)op + ADL_TEXT_BYTES);
            }
            op += ADL_TEXT_BYTES + op[7];
        } else if (kind == ADL_ROW) {
            if (left < ADL_ROW_BYTES || op[5] >= ADL_PAGE_ROWS || op[6] >= ADL_PAGE_COLS) return 0;
            w = 1;
            op += ADL_ROW_BYTES;
        } else if (kind == ADL_CIRCLE) {
            if (left < ADL_CIRCLE_BYTES || op[4] > 63u) return 0;
            if ((int)x - op[4] < e->lo) e->lo = (int)x - op[4];
            x += op[4];
            op += ADL_CIRCLE_BYTES;
        } else {
            return 0;
        }
        if ((int)x < e->lo) e->lo = (int)x;
        if ((int)(x + (w ? w - 1u : 0u)) > e->hi) e->hi = (int)(x + (w ? w - 1u : 0u));
    }
    return 1;
}

static void station(struct aprs_view_station *s, const char *call, uint32_t age, unsigned range, unsigned bearing)
{
    memset(s, 0, sizeof *s);
    strncpy(s->call, call, sizeof s->call - 1);
    s->age_s = age; s->has_range = range != 0;
    s->range_tenths = (uint16_t)range; s->bearing_deg = (uint16_t)bearing;
}

static void test_builder(void)
{
    uint8_t r[ADL_SIZE];
    struct adl_builder b;
    struct extent e;
    unsigned i;
    adl_begin(&b, r, ADL_SCREEN_HOME);
    adl_rect(&b, ADL_CLEAR, 1, 2, 300, 4);
    adl_text(&b, 5, 6, 100, ADL_STYLE(12, 1, 1), "HI  ");
    adl_text(&b, 5, 6, 100, ADL_STYLE(12, 0, 0), "   ");   /* blank text emits nothing */
    adl_circle(&b, 40, 50, 20);
    assert(adl_end(&b, 9) && parse(r, ADL_SCREEN_HOME, &e) && e.ops == 3);
    assert(r[4] == 9 && r[8 + 7 + 7] == 2);                 /* trailing spaces trimmed */
    assert(!parse(r, ADL_SCREEN_PANEL, &e));                /* screen mismatch */
    r[8] ^= 1; assert(!parse(r, ADL_SCREEN_HOME, &e)); r[8] ^= 1;   /* CRC covers ops */
    r[4] ^= 1; assert(!parse(r, ADL_SCREEN_HOME, &e)); r[4] ^= 1;   /* and the header */
    /* Overflow fails closed: magic cleared, never a truncated list. */
    adl_begin(&b, r, ADL_SCREEN_HOME);
    for (i = 0; i < 40; ++i) adl_text(&b, 0, 0, 10, 12, "ABCDEFGHIJKLMNOPQRSTUVWXYZ");
    assert(b.overflow && !adl_end(&b, 0) && r[0] == 0 && !parse(r, ADL_SCREEN_HOME, &e));
    /* Unprintable bytes never reach the head. */
    adl_begin(&b, r, ADL_SCREEN_HOME);
    adl_text(&b, 0, 0, 10, 12, "A\x01\x7f");
    assert(adl_end(&b, 0) && r[ADL_HEADER + ADL_TEXT_BYTES + 1] == '?' && r[ADL_HEADER + ADL_TEXT_BYTES + 2] == '?');
}

static void test_panel(void)
{
    uint8_t page[PAGE_BYTES], r[ADL_SIZE];
    struct extent e;
    unsigned kind, action;
    for (kind = PANEL_DASHBOARD; kind <= PANEL_EDITOR; ++kind)
        for (action = 0; action <= PANEL_APPLY; action += 8) {
            memset(page, ' ', sizeof page);
            page[0] = 9; page[1] = 85; page[2] = 0;
            memcpy(page + PAGE_HDR + 2 * PAGE_COLS, "> Selected row", 14);
            ui_panel_mark(page, kind);
            page[5] |= (uint8_t)action;
            assert(adl_panel(page, r) && parse(r, ADL_SCREEN_PANEL, &e));
            assert(e.lo >= 0 && e.hi < 320);
        }
    page[PAGE_HDR + 3 * PAGE_COLS] = 0x01;     /* unprintable row: stock painter */
    assert(r[0] == 'A' && !adl_panel(page, r) && !parse(r, ADL_SCREEN_PANEL, &e));
    memset(page, ' ', sizeof page); page[0] = 9; page[1] = 85; page[2] = 0;
    assert(!adl_panel(page, r));               /* untagged page */
}

static void test_home(void)
{
    struct adl_side s;
    uint8_t r[ADL_SIZE];
    struct extent e;
    unsigned side, event, warn, count, k;
    for (side = 0; side < 2; ++side)
        for (event = 0; event <= ADL_EVENT_HEARD; ++event)
            for (warn = 0; warn < 2; ++warn)
                for (count = 0; count <= ADL_SIDE_STATIONS; ++count) {
                    memset(&s, 0, sizeof s);
                    s.side = (uint8_t)side; s.event = (uint8_t)event; s.warn = (uint8_t)warn;
                    s.station_count = (uint8_t)count; s.heard = 65535; s.packets = 65535;
                    memset(s.status, 'W', APRS_VIEW_COLS); memset(s.detail, 'W', APRS_VIEW_COLS);
                    memset(s.warn_text, 'W', APRS_VIEW_COLS);
                    strcpy(s.heard_by, "WW7WWW-15");
                    s.heard_age_s = 0xFFFFFFFFu;
                    for (k = 0; k < ADL_SIDE_STATIONS; ++k)
                        station(&s.stations[k], "WW7WWW-15", 0xFFFFFFFFu, k ? 65535u - k : 999u, (k * 97u) % 360u);
                    assert(adl_home(&s, r, 0) && parse(r, ADL_SCREEN_HOME, &e));
                    /* Never touches the other band's half or the divider at x=159. */
                    if (side) assert(e.lo >= 160 && e.hi <= 319);
                    else assert(e.lo >= 0 && e.hi <= 158);
                }
    /* Compass dots stay inside the circle for every bearing and range. */
    memset(&s, 0, sizeof s);
    s.side = 1; s.station_count = 1;
    for (k = 0; k < 360; k += 7) {
        const uint8_t *op, *end;
        station(&s.stations[0], "N7X", 1, 1 + k * 37u, k);
        assert(adl_home(&s, r, 0));
        for (op = r + ADL_HEADER, end = op + r[5]; op < end;) {
            if (op[0] == ADL_FILL && op[4] == 4 && op[6] == 4) {
                int dx = (op[1] | op[2] << 8) + 2 - (int)(ADL_SIDE_X(1) + ADL_SIDE_W(1) - 24u);
                int dy = op[3] + 2 - 54;
                assert(dx * dx + dy * dy <= 18 * 18);
            }
            op += op[0] == ADL_TEXT ? ADL_TEXT_BYTES + op[7] : op[0] == ADL_ROW ? ADL_ROW_BYTES :
                  op[0] == ADL_CIRCLE ? ADL_CIRCLE_BYTES : ADL_RECT_BYTES;
        }
    }
}

static void test_main(void)
{
    uint8_t page[PAGE_BYTES], r[ADL_SIZE];
    struct adl_buttons s;
    struct extent e;
    unsigned a, bcn, focus;
    memset(page, 'W', sizeof page);
    page[0] = 9; page[1] = 85; page[2] = 0;
    ui_panel_mark(page, PANEL_LIST);
    page[PAGE_HDR + 2 * PAGE_COLS] = '>';
    for (a = 0; a < 3; ++a)
        for (bcn = 0; bcn < 4; ++bcn)
            for (focus = 0; focus < 3; ++focus) {
                memset(&s, 0, sizeof s);
                s.auto_state = (uint8_t)a; s.beacon_state = (uint8_t)bcn; s.focus = (uint8_t)focus;
                strcpy(s.count, "9:59"); strcpy(s.info[0], "TX B"); strcpy(s.info[1], "65535 sen");
                assert(adl_main(page, &s, r) && parse(r, ADL_SCREEN_PANEL, &e));
                assert(e.lo >= 0 && e.hi < 320);
            }
    ui_panel_mark(page, PANEL_DETAIL);
    assert(!adl_main(page, &s, r) && r[0] == 0);     /* only list pages */
}

int main(void)
{
    test_builder();
    test_main();
    test_panel();
    test_home();
    puts("APRS draw list: CRC/header guards, fail-closed overflow, panel kinds, home half bounds and compass passed");
    return 0;
}
