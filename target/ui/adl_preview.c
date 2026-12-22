/* Write display blocks composed by MAIN's real UI code for the head simulator.
 *
 *   adl_preview OUTDIR
 *
 * panel-*.blk carry a tagged Version page plus its draw list; home-*.blk carry
 * a dual-watch home block with an APRS-side draw list. tools/headsim/adl_drill.py
 * renders them through the packed head image. */
#include <stdio.h>
#include <string.h>
#include "aprs_adl_build.h"
#include "aprs_editor.h"
#include "../platform/plat.h"
#include "panel_layout.h"

#define BLOCK_SIZE 0x444u

static int save(const char *dir, const char *name, const uint8_t *block)
{
    char path[512];
    FILE *f;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    f = fopen(path, "wb");
    if (!f || fwrite(block, 1, BLOCK_SIZE, f) != BLOCK_SIZE) { perror(path); return 1; }
    return fclose(f) != 0;
}

static void panel_block(uint8_t *block, const uint8_t *page)
{
    memset(block, 0, BLOCK_SIZE);
    block[5] = 2;
    block[0x55] = 0x1d;
    memcpy(block + ADL_PAGE_OFFSET, page, PAGE_BYTES);
    if (!adl_panel(page, block + ADL_OFFSET)) fprintf(stderr, "panel page rejected\n");
    block[0x440] = 1;
}

static void tag(uint8_t *page, unsigned kind, unsigned action)
{
    page[0] = 9; page[1] = 85; page[2] = 0;
    ui_panel_mark(page, kind);
    page[5] |= (uint8_t)action;
}

static void heard(struct aprs_heard *h)
{
    static const char *const calls[] = {"NOCALL-0", "NOCALL-1", "NOCALL-2", "NOCALL-3", "NOCALL-4"};
    unsigned i;
    memset(h, 0, sizeof *h);
    h->count = 5;
    for (i = 0; i < 5; ++i) {
        strcpy(h->entries[i].call, calls[i]);
        h->entries[i].time_ms = 600000u - i * 97000u;
        h->entries[i].packets = (uint16_t)(4 - i % 4);
        strcpy(h->entries[i].packet, "!1234.56N/00123.45E>Hello");
    }
    h->detail = h->entries[0];
}

static int panels(const char *dir)
{
    struct aprs_editor e;
    struct aprs_preferences p;
    struct aprs_heard h;
    uint8_t page[PAGE_BYTES], block[BLOCK_SIZE];
    int bad = 0;
    aprs_preferences_default(&p);
    heard(&h);

    {
        /* The main list as aprs_target.c main_rows() lays it out. */
        static const char *const calls[] = {"NOCALL-0", "NOCALL-1", "NOCALL-2"};
        static const unsigned ranges[] = {76, 126, 19}, bearings[] = {44, 225, 90}, ages[] = {59, 120, 360};
        struct aprs_view_station st;
        char line[PAGE_COLS + 1];
        unsigned r, c;
        memset(page, ' ', sizeof page);
        aprs_editor_row(page, 0, "LAST HEARD");
        aprs_editor_row(page, 1, "APRS MENU / BACK: STATUS");
        for (r = 0; r < 3; ++r) {
            memset(&st, 0, sizeof st);
            strcpy(st.call, calls[r]); st.age_s = ages[r]; st.has_range = 1;
            st.range_tenths = (uint16_t)ranges[r]; st.bearing_deg = (uint16_t)bearings[r];
            for (c = 0; c < PAGE_COLS; ++c) line[c] = ' ';
            line[PAGE_COLS] = 0;
            aprs_view_station_row(line + 2, &st);
            aprs_editor_row(page, r + 2u, line);
        }
        tag(page, PANEL_LIST, PANEL_NO_ACTION); panel_block(block, page);
        {
            struct adl_buttons s;
            memset(&s, 0, sizeof s);
            s.auto_state = ADL_AUTO_ON; s.beacon_state = ADL_BEACON_READY; s.focus = 1;
            strcpy(s.count, "2:15"); strcpy(s.info[0], "TX A"); strcpy(s.info[1], "3 sent");
            if (!adl_main(page, &s, block + ADL_OFFSET)) bad = 1;
            bad |= save(dir, "panel-main.blk", block);
            s.auto_state = ADL_AUTO_OFF; s.beacon_state = ADL_BEACON_SENT; s.focus = 0;
            page[PAGE_HDR + 2 * PAGE_COLS] = '>';
            memcpy(block + ADL_PAGE_OFFSET, page, PAGE_BYTES);
            if (!adl_main(page, &s, block + ADL_OFFSET)) bad = 1;
            bad |= save(dir, "panel-main-sent.blk", block);
        }
    }

    aprs_editor_init(&e); e.page = EDITOR_SETTINGS; e.selected = 5;
    memset(page, ' ', sizeof page); aprs_editor_render(&e, &p, 0, 1, page);
    tag(page, PANEL_LIST, PANEL_SELECT); panel_block(block, page); bad |= save(dir, "panel-setup.blk", block);

    e.selected = 11;
    memset(page, ' ', sizeof page); aprs_editor_render(&e, &p, 0, 0x81, page);
    tag(page, PANEL_LIST, PANEL_SELECT); panel_block(block, page); bad |= save(dir, "panel-setup-units.blk", block);

    aprs_editor_init(&e); e.page = EDITOR_VALUE; e.field = 0; e.cursor = 2;
    memcpy(e.text, "NOCALL                  ", 24); e.text[24] = 0;
    memset(page, ' ', sizeof page); aprs_editor_render(&e, &p, 0, 1, page);
    tag(page, PANEL_EDITOR, PANEL_APPLY); panel_block(block, page); bad |= save(dir, "panel-editor.blk", block);

    aprs_editor_init(&e); e.page = EDITOR_HEARD_DETAIL;
    memset(page, ' ', sizeof page); aprs_heard_render(&e, &h, 600000u, 0, 0, page);
    tag(page, PANEL_DETAIL, PANEL_NO_ACTION); panel_block(block, page); bad |= save(dir, "panel-detail.blk", block);

    {
        struct adl_about about;
        memset(&about, 0, sizeof about);
        strcpy(about.call, "NOCALL-9"); about.release = "2026.12 test"; about.commit = "255343f"; memcpy(about.head, "1.26", 4);
        about.heard = 7; about.sent = 3; about.uptime_s = 2u * 3600u + 13u * 60u; about.armed = 1;
        memset(page, ' ', sizeof page);
        tag(page, PANEL_DETAIL, PANEL_NO_ACTION);
        memset(block, 0, BLOCK_SIZE);
        block[5] = 2; block[0x55] = 0x1d;
        memcpy(block + ADL_PAGE_OFFSET, page, PAGE_BYTES);
        if (!adl_about(&about, block + ADL_OFFSET)) { fprintf(stderr, "about overflow\n"); bad = 1; }
        block[0x440] = 1;
        bad |= save(dir, "panel-about.blk", block);
    }
    return bad;
}

static void station(struct aprs_view_station *s, const char *call, uint32_t age, unsigned range, unsigned bearing)
{
    memset(s, 0, sizeof *s);
    strcpy(s->call, call);
    s->age_s = age;
    s->has_range = range != 0;
    s->range_tenths = (uint16_t)range;
    s->bearing_deg = (uint16_t)bearing;
}

static void home_block(uint8_t *block, const struct adl_side *side)
{
    memset(block, 0, BLOCK_SIZE);
    block[5] = 2;
    block[0x55] = 3;
    block[0x68] = 0x40;
    if (!adl_home(side, block + ADL_OFFSET, 1)) fprintf(stderr, "home record overflow\n");
    block[0x440] = 1;
}

static int homes(const char *dir)
{
    struct adl_side s;
    uint8_t block[BLOCK_SIZE];
    int bad = 0;
    memset(&s, 0, sizeof s);
    s.side = 1;
    strcpy(s.status, "ARMED B  NEXT 2:15");
    strcpy(s.detail, "GPS JK02qn  TX 4m ago");
    s.heard = 7;
    s.packets = 4;
    s.station_count = 4;
    station(&s.stations[0], "NOCALL-0", 59, 123, 44);
    station(&s.stations[1], "NOCALL-1", 130, 202, 225);
    station(&s.stations[2], "NOCALL-2", 360, 31, 95);
    station(&s.stations[3], "NOCALL-3", 660, 0, 0);
    home_block(block, &s); bad |= save(dir, "home-drive-b.blk", block);

    s.side = 0; strcpy(s.status, "ARMED A  NEXT 2:15");
    home_block(block, &s); bad |= save(dir, "home-drive-a.blk", block);

    s.side = 1; s.warn = 1; strcpy(s.warn_text, "Select B to send  4m");
    home_block(block, &s); bad |= save(dir, "home-warn-b.blk", block);

    s.warn = 0; s.event = ADL_EVENT_HEARD; strcpy(s.heard_by, "NOCALL-1"); s.heard_age_s = 3;
    home_block(block, &s); bad |= save(dir, "home-heard-b.blk", block);

    s.event = ADL_EVENT_STATION;
    home_block(block, &s); bad |= save(dir, "home-station-b.blk", block);

    memset(&s, 0, sizeof s); s.side = 1;
    strcpy(s.status, "APRS OFF B"); strcpy(s.detail, "GPS WAIT");
    home_block(block, &s); bad |= save(dir, "home-empty-b.blk", block);
    return bad;
}

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: %s OUTDIR\n", argv[0]); return 2; }
    return panels(argv[1]) | homes(argv[1]);
}
