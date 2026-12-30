#define _GNU_SOURCE
#include "aprs_editor.h"
#include "home_key.h"
#include "../ais.h"
#include "../platform/plat.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* AX.25 address field: six shifted characters, then SSID byte. */
static unsigned ax25(uint8_t *out, const char *call, unsigned ssid, unsigned repeated, unsigned last)
{
    unsigned i, n=(unsigned)strlen(call);
    for(i=0;i<6u;++i)out[i]=(uint8_t)((i<n?call[i]:' ')<<1);
    out[6]=(uint8_t)(0x60u|ssid<<1|(repeated?0x80u:0u)|(last?1u:0u));
    return 7;
}
static void test_own(void)
{
    uint8_t f[64];
    char digi[10]={0};
    struct aprs_heard heard={0};
    unsigned n=0;
    n+=ax25(f+n,"APRS",0,0,0);
    n+=ax25(f+n,"N7TST",7,0,0);
    n+=ax25(f+n,"W7ACC",10,1,0);     /* repeated by W7ACC-10 */
    n+=ax25(f+n,"WIDE2",1,0,1);      /* not yet used */
    f[n++]=3;f[n++]=0xf0;memcpy(f+n,"!1234.56N/12345.67W>",20);n+=20;
    assert(aprs_heard_own(f,n,"N7TST",7,digi) && !strcmp(digi,"W7ACC-10"));
    assert(!aprs_heard_own(f,n,"N7TST",9,digi));         /* different SSID */
    assert(!aprs_heard_own(f,n,"N7TSTX",7,digi));        /* different call */
    f[20]&=(uint8_t)~0x80u;                              /* untraced: ours, repeater unknown */
    assert(aprs_heard_own(f,n,"N7TST",7,digi) && !digi[0]);
    f[20]|=0x80u; f[27]|=0x80u;                          /* traced DIGI*,WIDE2*: the named digi */
    assert(aprs_heard_own(f,n,"N7TST",7,digi) && !strcmp(digi,"W7ACC-10"));
    {   /* fill-in digi: W7XYZ-1*,WIDE1*,WIDE2-1 reports W7XYZ-1, not the alias */
        uint8_t g[64]; unsigned m=0;
        m+=ax25(g+m,"APRS",0,0,0); m+=ax25(g+m,"N7TST",7,0,0);
        m+=ax25(g+m,"W7XYZ",1,1,0); m+=ax25(g+m,"WIDE1",0,1,0); m+=ax25(g+m,"WIDE2",1,0,1);
        g[m++]=3;g[m++]=0xf0;g[m++]='>';
        assert(aprs_heard_own(g,m,"N7TST",7,digi) && !strcmp(digi,"W7XYZ-1"));
    }
    assert(aprs_heard_add(&heard,f,n,1000)==1 && aprs_heard_add(&heard,f,n,2000)==2);
    assert(heard.count==1 && heard.entries[0].packets==2);
    f[8]=0x01; assert(!aprs_heard_own(f,n,"N7TST",7,digi) && aprs_heard_add(&heard,f,n,3000)==0);
}

static void test_heard(void)
{
    struct aprs_heard heard = {0};
    uint8_t frame[22] = {0};
    unsigned i;
    for(i=7;i<13u;++i)frame[i]=(uint8_t)(' '<<1);
    frame[7]=(uint8_t)('A'<<1);
    frame[13]=31u;
    frame[14]=3u;
    frame[15]=0xf0u;
    memcpy(frame+16,"!test",6);
    aprs_heard_add(&heard,frame,sizeof frame,1000);
    assert(heard.count==1 && strcmp(heard.entries[0].call,"A-15")==0);
    assert(strcmp(heard.entries[0].packet,"!test.")==0);
    frame[7]=(uint8_t)('B'<<1);
    aprs_heard_add(&heard,frame,sizeof frame,2000);
    frame[7]=(uint8_t)('A'<<1);
    aprs_heard_add(&heard,frame,sizeof frame,3000);
    assert(heard.count==2 && heard.entries[0].time_ms==3000);
    assert(heard.entries[0].packets==2 && heard.entries[1].packets==1);
    heard.entries[0].packets=APRS_HEARD_PACKETS_MAX;
    aprs_heard_add(&heard,frame,sizeof frame,3000);
    assert(heard.entries[0].packets==APRS_HEARD_PACKETS_MAX);
    for(i=0;i<APRS_HEARD_CAPACITY;++i){
        frame[7]=(uint8_t)(('C'+i)<<1);
        aprs_heard_add(&heard,frame,sizeof frame,4000u+i);
    }
    assert(heard.count==APRS_HEARD_CAPACITY);
    assert(heard.entries[APRS_HEARD_CAPACITY-1].time_ms==4000);
}

static void test_station_range(void)
{
    struct aprs_coordinate from = {0, 0}, to;
    unsigned km10, bearing;
    const uint8_t north[] = "!0100.00N/00000.00E>";
    const uint8_t west[] = "@010000z0000.00N/00100.00W>";
    const uint8_t ambiguous[] = "!0100.  N/00000.00E>";
    const uint8_t invalid[] = "!9060.00N/18100.00E>";
    uint8_t compressed[] = "!/!!!!!!!!>   ";
    unsigned i, x = 180u * 190463u, y = 90u * 380926u;
    assert(aprs_geo_position(north,sizeof north-1,&to));
    aprs_geo_range(&from,&to,&km10,&bearing);
    assert(km10==1112 && bearing==0);
    assert(aprs_geo_position(west,sizeof west-1,&to));
    aprs_geo_range(&from,&to,&km10,&bearing);
    assert(km10==1112 && bearing==270);
    assert(!aprs_geo_position(ambiguous,sizeof ambiguous-1,&to));
    assert(!aprs_geo_position(invalid,sizeof invalid-1,&to));
    assert(!aprs_geo_position(north,10,&to));
    for(i=4;i>0;--i){
        compressed[i+1]=(uint8_t)(33u+y%91u); y/=91u;
        compressed[i+5]=(uint8_t)(33u+x%91u); x/=91u;
    }
    assert(aprs_geo_position(compressed,sizeof compressed-1,&to));
    assert(to.latitude==0 && to.longitude==0);
    aprs_geo_range(&from,&to,&km10,&bearing);
    assert(!km10 && bearing==360);
    from.longitude=10740000; to.longitude=-10740000;
    aprs_geo_range(&from,&to,&km10,&bearing);
    assert(km10==2224 && bearing==90);
    from.longitude=0; to.longitude=10800000;
    aprs_geo_range(&from,&to,&km10,&bearing);
    assert(km10>=200140 && km10<=200170 && bearing==360);
}

static unsigned mic_frame(uint8_t *f, const char *destination, const char *info, unsigned size)
{
    unsigned n = ax25(f, destination, 0, 0, 0);
    n += ax25(f+n, "K7MIC", 9, 0, 1);
    f[n++] = 3; f[n++] = 0xf0;
    memcpy(f+n, info, size);
    return n + size;
}
static void test_mic_e(void)
{
    /* APRS 1.01 chapter 10 worked example: 33 25.64 N, 112 07.74 W,
     * 20 knots, course 251, message bits 100 (Returning). */
    static const char spec[] = "`(_fn\"Oj/";
    static const struct { const char *call; unsigned mic; } status[] = {
        {"SSSUVT",1},{"SS2UVT",2},{"S3SUVT",3},{"S32UVT",4},{"3SSUVT",5},{"3S2UVT",6},
        {"33SUVT",7},{"332UVT",8},{"DDCUVT",9},{"D32UVT",12},{"33CUVT",15},{"SD2UVT",0},
    };
    struct aprs_report r;
    struct aprs_heard heard = {0};
    struct aprs_editor editor = {0};
    uint8_t f[128], page[PAGE_BYTES], bad[16];
    char speed[10];
    unsigned i, n;
    ax25(f, "S32UVT", 0, 0, 0);
    assert(aprs_geo_report(f, (const uint8_t *)spec, 9, &r) && r.mic == 4);
    assert(r.position.latitude == 33*60000+25640 && r.position.longitude == -(112*60000+7740));
    assert(r.speed_knots == 20 && r.course == 251 && !r.weather);
    for (i = 0; i < sizeof status / sizeof status[0]; ++i) {
        ax25(f, status[i].call, 0, 0, 0);
        assert(aprs_geo_report(f, (const uint8_t *)spec, 9, &r) && r.mic == status[i].mic);
    }
    /* South, east, no longitude offset: 12 07.74 E. */
    ax25(f, "S32564", 0, 0, 0);
    assert(aprs_geo_report(f, (const uint8_t *)spec, 9, &r));
    assert(r.position.latitude == -(33*60000+25640) && r.position.longitude == 12*60000+7740);
    /* Offset longitudes: 'v' is 90 -> 0 degrees, 'l' is 80 -> 100 degrees. */
    ax25(f, "S32UVT", 0, 0, 0);
    memcpy(bad, spec, 9); bad[1] = 28+90;
    assert(aprs_geo_report(f, bad, 9, &r) && r.position.longitude == -7740);
    bad[1] = 28+80;
    assert(aprs_geo_report(f, bad, 9, &r) && r.position.longitude == -(100*60000+7740));
    /* Ambiguous: no range, but motion and status stand. */
    ax25(f, "S32UVL", 0, 0, 0);
    assert(!aprs_geo_report(f, (const uint8_t *)spec, 9, &r) && r.speed_knots == 20 && r.mic == 4);
    /* Rejected: short, illegal destination, control byte, bad minutes. */
    ax25(f, "S32UVT", 0, 0, 0);
    assert(!aprs_geo_report(f, (const uint8_t *)spec, 8, &r) && !r.mic);
    memcpy(bad, spec, 9); bad[3] = 27; assert(!aprs_geo_report(f, bad, 9, &r) && !r.mic);
    memcpy(bad, spec, 9); bad[2] = 127; assert(aprs_geo_report(f, bad, 9, &r)); /* 99 - 60 = 39 */
    ax25(f, "APRS", 0, 0, 0); assert(!aprs_geo_report(f, (const uint8_t *)spec, 9, &r) && !r.mic);
    ax25(f, "S37UVT", 0, 0, 0); assert(!aprs_geo_report(f, (const uint8_t *)spec, 9, &r));

    /* Whole frames: type byte, altitude and device suffix leave the preview. */
    n = mic_frame(f, "S32UVT", "`(_fn\"Oj/`\"4T}146.520 MHz_%\r", 28);
    assert(aprs_heard_add(&heard, f, n, 1000) == 1);
    assert(heard.entries[0].has_position && heard.entries[0].motion == 126);
    assert(!strcmp(heard.entries[0].packet, "146.520 MHz"));
    heard.detail = heard.entries[0];
    aprs_heard_render(&editor, &heard, 3000, 0, 0, page);
    assert(!memcmp(page+PAGE_HDR+PAGE_COLS*5, "23 mph  250 T W ", 16));
    assert(!memcmp(page+PAGE_HDR+PAGE_COLS*6, "Returning ", 10));
    aprs_heard_speed(speed, &heard.detail, 1); assert(!strcmp(speed, "37 km/h"));
    n = mic_frame(f, "S32UVT", "`(_fn\"Oj/>=", 11);
    assert(aprs_heard_add(&heard, f, n, 2000) == 2 && !heard.entries[0].packet[0]);
    n = mic_frame(f, "S32UVT", "`(_fn\"Oj/", 9);
    assert(aprs_heard_add(&heard, f, n, 2000) == 2 && !heard.entries[0].packet[0]);
    heard.detail.speed_knots = 1023;
    aprs_heard_speed(speed, &heard.detail, 1); assert(!strcmp(speed, "1895 km/h"));
    /* Arbitrary bytes stay in bounds (ASan) and never yield a wild position. */
    for (i = 0; i < 200000u; ++i) {
        static uint32_t seed = 1;
        uint8_t *q = malloc(40);
        unsigned size, k;
        for (k = 0; k < 40; ++k) { seed = seed*1664525u+1013904223u; q[k] = (uint8_t)(seed>>24); }
        size = 1u + q[39] % 33u;
        q[6] = "`'!=/@"[q[38] % 6u];
        for (k = 0; k < 6u; ++k) q[k] = (uint8_t)(('0' + q[k] % 42u) << 1);
        q = realloc(q, 6u + size);
        if (aprs_geo_report(q, q+6, size, &r))
            assert(r.position.latitude <= 5400000 && r.position.latitude >= -5400000 &&
                   r.position.longitude <= 10800000 && r.position.longitude >= -10800000);
        assert(r.mic < 16 && r.course <= 360 && r.text + r.text_length <= size);
        free(q);
    }
}
static unsigned info_frame(uint8_t *f, const char *call, const char *info)
{
    unsigned n = ax25(f, "APRS", 0, 0, 0);
    n += ax25(f+n, call, 0, 0, 1);
    f[n++] = 3; f[n++] = 0xf0;
    memcpy(f+n, info, strlen(info));
    return n + (unsigned)strlen(info);
}
static void test_position_kept(void)
{
    struct aprs_heard heard = {0};
    struct aprs_editor editor = {0};
    struct aprs_coordinate here = {0, 0};
    uint8_t f[128], page[PAGE_BYTES];
    unsigned n = info_frame(f, "K7POS", "!0100.00N/00000.00E>090/042");
    const uint32_t start = 0xffff0000u;  /* across the uint32 wrap */
    uint32_t now = start;
    aprs_heard_add(&heard, f, n, now);
    n = info_frame(f, "K7POS", ">on my way");
    now += 10000u; aprs_heard_add(&heard, f, n, now);
    assert(heard.count == 1 && heard.entries[0].has_position && heard.entries[0].position.latitude == 60000);
    assert(!heard.entries[0].speed_knots && !heard.entries[0].motion); /* motion is not carried */
    /* Status packets every 20 s never refresh the position's age. */
    while (now - start < 20u*60000u) { now += 20000u; aprs_heard_add(&heard, f, n, now); }
    assert(heard.entries[0].has_position);
    assert(aprs_heard_position_age(&heard.entries[0], now) / 60000u >= 18u &&
           aprs_heard_position_age(&heard.entries[0], now) / 60000u <= 21u);
    heard.detail = heard.entries[0];
    aprs_heard_render(&editor, &heard, now, &here, 1, page);
    assert(!memcmp(page+PAGE_HDR+PAGE_COLS*3, "111.2 km  0 T N  ", 17));
    assert(memmem(page+PAGE_HDR+PAGE_COLS*3, PAGE_COLS, "m old", 5));
    while (now - start < 32u*60000u) { now += 20000u; aprs_heard_add(&heard, f, n, now); }
    assert(!heard.entries[0].has_position);
    /* A long silence cannot alias the seven-bit stamp. */
    n = info_frame(f, "K7POS", "!0100.00N/00000.00E>");
    aprs_heard_add(&heard, f, n, now);
    n = info_frame(f, "K7POS", ">back");
    aprs_heard_add(&heard, f, n, now + (128u << 16));
    assert(!heard.entries[0].has_position);
}
static void test_objects(void)
{
    struct aprs_heard heard = {0};
    struct aprs_report r;
    uint8_t f[128];
    char name[10], text[64];
    unsigned i, n, live;
    static const char object[] = ";LEADER   *092345z4903.50N/07201.75W>088/036lead";
    static const char item[] = ")AID #2!4903.50N/07201.75WA", killed[] = ")AID #2_4903.50N/07201.75WA";
    assert(aprs_geo_object((const uint8_t *)object, sizeof object-1, name, &live, &r));
    assert(!strcmp(name, "LEADER") && live && r.course == 88 && r.speed_knots == 36);
    assert(r.position.latitude == 49*60000+3500 && r.text_length == 4 && !memcmp(object+r.text, "lead", 4));
    for (i = 0; i < sizeof object; ++i) /* every truncation is refused or in bounds */
        if (aprs_geo_object((const uint8_t *)object, i, name, &live, &r)) assert(r.text + r.text_length <= i);
    assert(!aprs_geo_object((const uint8_t *)")AB!4903.50N/07201.75WA", 23, name, &live, &r));
    n = info_frame(f, "K7ABC", object);
    assert(aprs_heard_add(&heard, f, n, 1000) == 1 && aprs_heard_object(&heard, f, n, 1000) == 1);
    /* The sender leads; the object follows with its own position and sender. */
    assert(heard.count == 2 && !strcmp(heard.entries[0].call, "K7ABC") && !heard.entries[0].has_position);
    assert(heard.entries[1].object && !strcmp(heard.entries[1].call, "LEADER") && heard.entries[1].has_position);
    assert(!strcmp(heard.entries[1].packet, "K7ABC lead") && heard.entries[1].motion == 45);
    assert(aprs_heard_add(&heard, f, n, 2000) == 2 && aprs_heard_object(&heard, f, n, 2000) == 2);
    assert(heard.count == 2 && heard.entries[1].packets == 2);
    n = info_frame(f, "K7ABC", item);
    aprs_heard_add(&heard, f, n, 3000); assert(aprs_heard_object(&heard, f, n, 3000) == 1 && heard.count == 3);
    n = info_frame(f, "K7ABC", killed);
    aprs_heard_add(&heard, f, n, 4000); assert(!aprs_heard_object(&heard, f, n, 4000) && heard.count == 2);
    /* A station and an object may share a name. */
    n = info_frame(f, "LEADER", ">x");
    aprs_heard_add(&heard, f, n, 4000); assert(heard.count == 3 && !heard.entries[0].object);
    /* Objects replace objects past the cap, never stations. */
    for (i = 0; i < 9u; ++i) {
        snprintf(text, sizeof text, ";OBJ%u     *092345z4903.50N/07201.75W>", i);
        n = info_frame(f, "K7ABC", text);
        aprs_heard_add(&heard, f, n, 5000+i); aprs_heard_object(&heard, f, n, 5000+i);
    }
    assert(heard.count == 6);
    for (i = 0, n = 0; i < heard.count; ++i) n += heard.entries[i].object;
    assert(n == APRS_HEARD_OBJECTS && !strcmp(heard.entries[1].call, "OBJ8"));
    /* Ships (ais.h) come without a sending station, newest first, and may fill the list. */
    {
        static struct aprs_heard sea; uint8_t m[21], ship[AIS_WRAPPED_MAX];
        static const uint8_t moored[21] = {0x04,0x71,0xd8,0x66,0x14,0x00,0x17,0xcf,0xf1,0x28,0x03};
        for (i = 0; i < APRS_HEARD_CAPACITY + 3u; ++i) {
            memcpy(m, moored, sizeof m); m[4] = (uint8_t)(i << 4);
            n = ais_to_aprs(m, sizeof m, ship); assert(n && ais_frame(ship, n));
            assert(aprs_heard_object(&sea, ship, n, 1000 + i) == 1 && sea.entries[0].object && sea.entries[0].has_position);
            assert(!memcmp(sea.entries[0].call, ship + 24, 9) && !memcmp(sea.entries[0].packet, "AIS Ship", 8));
        }
        assert(sea.count == APRS_HEARD_CAPACITY && aprs_heard_object(&sea, ship, n, 9000) == 2 && sea.entries[0].packets == 2);
    }
}
static void test_extensions(void)
{
    static const uint8_t moving[] = "!4903.50N/07201.75W>088/036", stopped[] = "!4903.50N/07201.75W>000/000";
    static const uint8_t phg[] = "!4903.50N/07201.75W#PHG5132", wx[] = "!4903.50N/07201.75W_220/004";
    /* APRS 1.01 chapter 9: "7P[" is course 88, 36.2 knots. */
    static const uint8_t packed[] = "=/5L!!<*e7>7P[", range[] = "=/5L!!<*e7>{?!", altitude[] = "=/5L!!<*e7OS]S";
    struct aprs_report r;
    assert(aprs_geo_report(0, moving, sizeof moving-1, &r) && r.course == 88 && r.speed_knots == 36);
    assert(aprs_geo_report(0, stopped, sizeof stopped-1, &r) && !r.course && !r.speed_knots);
    assert(aprs_geo_report(0, phg, sizeof phg-1, &r) && !r.speed_knots);
    assert(aprs_geo_report(0, wx, sizeof wx-1, &r) && r.weather && !r.speed_knots);
    assert(aprs_geo_report(0, packed, sizeof packed-1, &r) && r.course == 88 && r.speed_knots == 36);
    assert(aprs_geo_report(0, range, sizeof range-1, &r) && !r.speed_knots);
    assert(aprs_geo_report(0, altitude, sizeof altitude-1, &r) && !r.speed_knots);
}

#ifdef APRS_F_SWAP
#ifdef APRS_STORAGE_ENABLE
#define PIN_NOTICE "  Save all?"
#else
#define PIN_NOTICE "  RAM only"
#endif
/* The whole row, so a leftover from a longer text cannot pass. */
static int row_is(const uint8_t *page, unsigned n, const char *text)
{
    char want[PAGE_COLS + 1];
    snprintf(want, sizeof want, "%-*s", (int)PAGE_COLS, text);
    return !memcmp(page + PAGE_HDR + PAGE_COLS * n, want, PAGE_COLS);
}

/* Swap builds: every position can be chosen, whether used, free or unseen. */
static void test_home_swap(void)
{
    static const char *const source[] = {"", "V/M", "CALL", "MW", "SCAN", "MONI",
        "SKIP", "DTMF", "VOICE", "LOW", "GPS", "DUP", "TONE", "REC", "SCOPE"};
    static const char *const state[] = {"unseen", "swap", "free"};
    for (unsigned from = 0; from <= APRS_HOME_KEY_MAX; ++from)
        for (unsigned key = 0; key <= APRS_HOME_KEY_MAX; ++key)
            for (unsigned k = 0; k < 3; ++k)
                for (unsigned confirm = 0; confirm < 3; ++confirm) {
                    static const unsigned keys[] = {EDITOR_BACK, EDITOR_MENU, EDITOR_QUICK};
                    struct aprs_editor s;
                    struct aprs_preferences p, before;
                    uint8_t page[PAGE_BYTES];
                    char text[40], pin[16];
                    aprs_editor_init(&s);
                    aprs_preferences_default(&p);
                    before = p;
                    s.home_key = (uint8_t)from;
                    s.home_seen = k ? (uint16_t)(1u << key) : 0;
                    s.home_blank = k == 2 ? (uint16_t)(1u << key) : 0;
                    s.page = EDITOR_SETTINGS;
                    s.selected = FIELD_HOME_KEY;
                    assert(aprs_editor_key(&s, EDITOR_QUICK, &p) == EDITOR_NONE);
                    assert(s.page == EDITOR_VALUE && s.cursor == from);
                    aprs_editor_dial(&s, 1, (int)key - (int)from, &p);
                    assert(s.cursor == key && s.home_key == from);
                    snprintf(pin, sizeof pin, "F-%u/%u", home_key_page(key), home_key_column(key) + 1);
                    aprs_editor_render(&s, &p, 0, 0, page);
                    snprintf(text, sizeof text, "%s %s", pin, key ? state[k] : "restore");
                    assert(row_is(page, 4, text));
                    snprintf(text, sizeof text, "%s moves to F-3/5", source[key]);
                    assert(row_is(page, 5, key ? text : "Restore stock order? OK"));
                    assert(row_is(page, 6, "Save then restart radio"));
                    /* Choosing only drafts the pin; saving stays a second step. */
                    assert(aprs_editor_key(&s, keys[confirm], &p) == EDITOR_NONE);
                    assert(s.page == EDITOR_SETTINGS);
                    if (confirm) {
                        assert(s.home_key == key && s.selected == FIELD_SAVE);
                        snprintf(text, sizeof text, "Pin APRS %s%s", pin, PIN_NOTICE);
                        assert(!strcmp(s.notice, text));
                        aprs_editor_render(&s, &p, 0, 0, page);
                        assert(row_is(page, 0, text));
                        assert(aprs_editor_key(&s, EDITOR_QUICK, &p) == EDITOR_SAVE);
                    } else {
                        assert(s.home_key == from && s.selected == FIELD_HOME_KEY && !s.notice[0]);
                    }
                    assert(aprs_preferences_equal(&p, &before));
                }
}
#endif

static void test_home_key(void)
{
    struct aprs_editor s;
    struct aprs_preferences p, before;
    uint8_t page[PAGE_BYTES];
    aprs_editor_init(&s);
    aprs_preferences_default(&p);
    before = p;
    aprs_editor_key(&s, EDITOR_MENU, &p);
    aprs_editor_dial(&s, 0, -1, &p);
    aprs_editor_render(&s, &p, 0, 0, page);
#ifndef APRS_HOME_KEY_TRIAL
    assert(s.selected == FIELD_SMART);
    assert(!memcmp(page + PAGE_HDR + PAGE_COLS * 3, "          ", 10));
    s.selected = FIELD_HOME_KEY; /* a stale selection cannot open a hidden row */
    aprs_editor_key(&s, EDITOR_QUICK, &p);
    assert(s.page == EDITOR_SETTINGS);
#else
    assert(s.selected == FIELD_HOME_KEY);
    assert(!memcmp(page + PAGE_HDR + PAGE_COLS * 3, "> Home key    F-3/5", 19));
    aprs_editor_key(&s, EDITOR_QUICK, &p);
    assert(s.page == EDITOR_VALUE);
    aprs_editor_dial(&s, 0, -1, &p);
    assert(s.cursor == 14 && !s.home_key);
    aprs_editor_key(&s, EDITOR_BACK, &p);
    assert(s.page == EDITOR_SETTINGS && !s.home_key);
    aprs_editor_key(&s, EDITOR_QUICK, &p);
    for (unsigned i = 1; i <= 15; ++i) {
        aprs_editor_dial(&s, 1, 1, &p);
        assert(s.cursor == i % 15 && home_key_code(s.cursor));
    }
    aprs_editor_dial(&s, 0, 6, &p);
    s.home_seen = (1u<<6) | (1u<<7) | (1u<<9) | 1u;
    s.home_blank = (1u<<7) | 1u;
    aprs_editor_render(&s, &p, 0, 0, page);
    assert(!memcmp(page + PAGE_HDR + PAGE_COLS * 2, "1=X  2=+  3=?  4=X  5=?", 23));
    assert(!memcmp(page + PAGE_HDR + PAGE_COLS * 3, "^^^ ", 4));
#ifdef APRS_F_SWAP
    /* An occupied key is offered as a swap. Pin it, then pick again. */
    assert(row_is(page, 4, "F-2/1 swap") && row_is(page, 5, "SKIP moves to F-3/5"));
    aprs_editor_key(&s, EDITOR_MENU, &p);
    assert(s.page == EDITOR_SETTINGS && s.home_key == 6 && s.selected == FIELD_SAVE);
    s.selected = FIELD_HOME_KEY;
    aprs_editor_render(&s, &p, 0, 0, page);
    assert(row_is(page, 2 + FIELD_HOME_KEY % EDITOR_LIST_ROWS, "> Home key    F-2/1 swap"));
    aprs_editor_key(&s, EDITOR_QUICK, &p);
    assert(s.page == EDITOR_VALUE && s.cursor == 6 && s.home_key == 6);
#else
    assert(!memcmp(page + PAGE_HDR + PAGE_COLS * 4, "F-2/1 in use", 12));
    assert(!memcmp(page + PAGE_HDR + PAGE_COLS * 5, "Dial to a free key or BACK", PAGE_COLS));
    aprs_editor_key(&s, EDITOR_MENU, &p);
    aprs_editor_key(&s, EDITOR_QUICK, &p);
    assert(s.page == EDITOR_VALUE && s.cursor == 6 && !s.home_key);
#endif
    aprs_editor_dial(&s, 1, 1, &p);
    aprs_editor_key(&s, EDITOR_MENU, &p);
    assert(s.page == EDITOR_SETTINGS && s.home_key == 7);
    aprs_editor_render(&s, &p, 0, 0, page);
    assert(s.selected == FIELD_SAVE && strstr(s.notice, "Pin APRS F-2/2"));
    aprs_editor_dial(&s, 0, FIELD_HOME_KEY-FIELD_SAVE, &p);
    aprs_editor_key(&s, EDITOR_QUICK, &p);
    aprs_editor_dial(&s, 1, -1, &p);
    aprs_editor_key(&s, EDITOR_BACK, &p);
    assert(s.page == EDITOR_SETTINGS && s.home_key == 7);
    aprs_editor_key(&s, EDITOR_QUICK, &p);
    aprs_editor_dial(&s, 1, -7, &p);
    aprs_editor_render(&s, &p, 0, 0, page);
    assert(!memcmp(page + PAGE_HDR + PAGE_COLS * 2 + 20, "5=+", 3));
    assert(!memcmp(page + PAGE_HDR + PAGE_COLS * 3 + 20, "^^^", 3));
    aprs_editor_dial(&s, 1, 1, &p);
    aprs_editor_key(&s, EDITOR_QUICK, &p);
    assert(s.page == EDITOR_SETTINGS && s.home_key == 1);
    aprs_editor_render(&s, &p, 0, 0, page);
    assert(s.selected == FIELD_SAVE && strstr(s.notice, "Pin APRS F-1/1"));
#endif
    assert(aprs_preferences_equal(&p, &before));
}

int main(void)
{
    test_home_key();
#ifdef APRS_F_SWAP
    test_home_swap();
#endif
    struct aprs_editor s;struct aprs_preferences p;
    struct {uint32_t before;uint8_t page[PAGE_BYTES];uint32_t after;} b={0x12345678,{0},0x87654321};
    unsigned i;test_station_range();test_heard();test_own();test_mic_e();test_extensions();test_position_kept();test_objects();aprs_editor_init(&s);aprs_preferences_default(&p);
    /* Main page: Auto and Beacon buttons, then two stations. */
    s.heard_count=2;assert(s.selected==MAIN_AUTO);
    assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_NONE); /* nothing shown yet: inert */
    assert(aprs_editor_key(&s,EDITOR_BACK,&p)==EDITOR_NONE&&s.page==EDITOR_STATUS); /* BACK is stock's */
    s.displayed_auto='A';assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_ARM);
    s.displayed_auto='D';assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_DISARM);
    /* Touch picks its button whatever has focus, and still acts on its label. */
    s.displayed_beacon='N';assert(aprs_editor_key(&s,EDITOR_BEACON_BUTTON,&p)==EDITOR_SEND&&s.selected==MAIN_SEND);
    s.displayed_beacon=0;assert(aprs_editor_key(&s,EDITOR_BEACON_BUTTON,&p)==EDITOR_NONE); /* just sent */
    s.displayed_beacon='C';assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_DISARM);   /* cancel queued */
    assert(aprs_editor_key(&s,EDITOR_AUTO_BUTTON,&p)==EDITOR_DISARM&&s.selected==MAIN_AUTO);
    aprs_editor_dial(&s,0,2,&p);assert(s.selected==MAIN_STATIONS);
    aprs_editor_dial(&s,0,1,&p);aprs_editor_key(&s,EDITOR_QUICK,&p);assert(s.page==EDITOR_HEARD_DETAIL);
    aprs_editor_key(&s,EDITOR_BACK,&p);assert(s.page==EDITOR_STATUS&&s.selected==MAIN_STATIONS+1);
    aprs_editor_dial(&s,0,1,&p);assert(s.selected==MAIN_AUTO); /* wraps: no Settings/Status rows */
    aprs_editor_key(&s,EDITOR_MENU,&p);assert(s.page==EDITOR_SETTINGS&&s.selected==0); /* MENU: settings */
    aprs_editor_key(&s,EDITOR_BACK,&p);assert(s.page==EDITOR_STATUS&&s.selected==MAIN_AUTO);
    aprs_editor_key(&s,EDITOR_MENU,&p);
    s.selected=FIELD_STATUS;aprs_editor_key(&s,EDITOR_QUICK,&p);assert(s.page==EDITOR_DETAILS);
    assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_NONE&&s.page==EDITOR_DETAILS);
    aprs_editor_key(&s,EDITOR_BACK,&p);assert(s.page==EDITOR_SETTINGS&&s.selected==FIELD_STATUS);
    s.selected=0;
    /* Settings: five rows, no help row, title says unsaved edits. */
    aprs_editor_render(&s,&p,0,0x80u,b.page);
    assert(!memcmp(b.page+PAGE_HDR,"SETTINGS   unsaved edits",24));
    assert(!memcmp(b.page+PAGE_HDR+PAGE_COLS*6,"  Comment",9));
    s.selected=11;aprs_editor_render(&s,&p,0,0,b.page);
    assert(!memcmp(b.page+PAGE_HDR+PAGE_COLS*3,"> Last Heard",12));
    aprs_editor_key(&s,EDITOR_QUICK,&p);assert(s.page==EDITOR_STATUS && !aprs_pref_band(&p));
    aprs_editor_key(&s,EDITOR_MENU,&p);
    s.selected=10;aprs_editor_key(&s,EDITOR_QUICK,&p);aprs_editor_dial(&s,1,1,&p);assert(p.interval_s==210);
    aprs_editor_key(&s,EDITOR_BACK,&p);assert(p.interval_s==180&&s.page==EDITOR_SETTINGS);
    s.selected=0;aprs_editor_key(&s,EDITOR_QUICK,&p);aprs_editor_dial(&s,1,1,&p);
    aprs_editor_key(&s,EDITOR_MENU,&p);assert(p.packet.source.call[0]=='O'); /* edit buffer committed */
    s.selected=1;aprs_editor_key(&s,EDITOR_QUICK,&p);aprs_editor_dial(&s,1,16,&p);assert(p.packet.source.ssid==0);
    aprs_editor_key(&s,EDITOR_QUICK,&p);assert(s.page==EDITOR_SETTINGS);
    s.selected=FIELD_APPLY;assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_APPLY);
    s.selected=FIELD_SAVE;assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_SAVE);
    s.selected=FIELD_CANCEL;assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_REVERT&&s.page==EDITOR_STATUS);
    for(i=0;i<10000;++i){
        if(i%13==0)aprs_editor_key(&s,EDITOR_MENU,&p);
        else if(i%7==0)aprs_editor_key(&s,EDITOR_QUICK,&p);
        else aprs_editor_dial(&s,i%2,(i%5)-2,&p);
        aprs_editor_render(&s,&p,i%3,0,b.page);
        assert(b.before==0x12345678&&b.after==0x87654321);
    }
    puts("APRS editor: main list, displayed Auto TX, settings rows and units, draft edit/cancel, bounds and fixed-page guards passed");return 0;
}
