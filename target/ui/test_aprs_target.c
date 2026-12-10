#define _GNU_SOURCE
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "aprs_target.c"
uint8_t aprs_ui_test_ram[0x20000] __attribute__((aligned(4)));
static uint32_t mapped;
static unsigned maps, pushes, push_fails;
static unsigned test_module_on, module_calls, module_event;
static int32_t module_value;
const struct ram_ui_module *aprs_ui_test_module(void)
{
    static const struct ram_ui_module module = {{0, 0, 0, 0}, 0};
    return test_module_on ? &module : 0;
}
uint32_t aprs_ui_test_module_input(uint32_t event, int32_t value)
{
    ++module_calls;
    module_event = event;
    module_value = value;
    if (event == MODULE_UI_SELECT) return MODULE_UI_READ_STATUS;
    return event == MODULE_UI_BACK ? MODULE_UI_PASS : MODULE_UI_CONSUMED;
}
void aprs_ui_test_module_page(uint8_t *buf, struct overlay *overlay)
{
    assert(!overlay);
    buf[PAGE_HDR] = 'U';
}
static unsigned menu_builds;
uint32_t aprs_ui_test_menu_page(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    (void)b; (void)c; (void)d; ++menu_builds; return a + 1u;
}
static char badge_mark;
void aprs_home_badge(char band) { badge_mark = band; }
/* The dashboard adapter is the RAM interpreter; the binding test supplies
 * its own model input so Monitor composition can be checked here. */
static struct aprs_view_input dashboard_in;
void aprs_dashboard_input(struct aprs_view_input *in) { *in = dashboard_in; }
uint32_t aprs_ui_test_map(uint32_t event) { (void)event; ++maps; return mapped; }
void aprs_ui_test_push(uint16_t id, uint16_t state)
{
    assert(id == 0x56 && !state); ++pushes;
    if (push_fails) return;
    aprs_ui_test_ram[0x13984] = 0x56; aprs_ui_test_ram[0xce9] = 0x1d;
    aprs_ui_test_ram[0x139d7] = 1;                /* stock push advanced the depth */
}
static void w32(unsigned a, uint32_t n)
{
    for (unsigned i = 0; i < 4; ++i) aprs_ui_test_ram[a+i] = (uint8_t)(n >> (24-i*8));
}
static void key(unsigned cls, unsigned code)
{
    aprs_ui_test_ram[0x12046] = aprs_ui_test_ram[0x12002] = (uint8_t)cls;
    aprs_ui_test_ram[0x12047] = aprs_ui_test_ram[0x12003] = (uint8_t)code;
}
/* Screen id (u16, big-endian at 0x13983) and the stock stack depth. */
static void screen(unsigned id, unsigned depth)
{
    aprs_ui_test_ram[0x13983] = (uint8_t)(id >> 8); aprs_ui_test_ram[0x13984] = (uint8_t)id;
    aprs_ui_test_ram[0x139d7] = (uint8_t)depth;
}
static void release(void) { key(0, 0); aprs_ui_tick(); }
static void reset(void)
{
    memset(aprs_ui_test_ram, 0, sizeof aprs_ui_test_ram); mapped = 0; maps = pushes = push_fails = 0;
    w32(0x1c3f0, 0x53564331); w32(BEACON_STATUS_ADDR, BEACON_STATUS_MAGIC);
    aprs_ui_test_ram[BEACON_STATUS_ADDR + offsetof(struct beacon_status, rev)+1] = BEACON_STATUS_TIMED_REV;
    aprs_ui_test_ram[0xce9] = 3; memcpy(aprs_ui_test_ram+0xe28, "F-3  ", 5);
    aprs_settings_init();
    aprs_ui_tick();
}
static void open_view(void)
{
    key(3, 0x17); assert(!aprs_ui_action(0x21));
    assert(!aprs_ui_test_ram[0x1c3f8] && STATE->pending_open);
    aprs_ui_tick(); assert(pushes == 1 && STATE->owned && STATE->opens == 1);
    assert(STATE->open_depth == 1 && !STATE->suspended);
    release(); aprs_ui_page(aprs_ui_test_ram+0xd1c);
    assert(!memcmp(aprs_ui_test_ram + 0xd1cu + PAGE_HDR + PAGE_COLS, "APRS MENU / BACK: STATUS", 24));
    assert(EDITOR->page == EDITOR_STATUS && EDITOR->selected == MAIN_AUTO); /* never on Beacon now */
}
static int page_row(unsigned row, const char *text)
{
    return !memcmp(aprs_ui_test_ram + 0xd1cu + PAGE_HDR + PAGE_COLS * row, text, strlen(text));
}
static void w16(unsigned a, unsigned n)
{
    aprs_ui_test_ram[a] = (uint8_t)(n >> 8); aprs_ui_test_ram[a + 1] = (uint8_t)n;
}
static void test_monitor(void)
{
    uint8_t *page = aprs_ui_test_ram + 0xd1c;
    const unsigned flags = BEACON_STATUS_ADDR + offsetof(struct beacon_status, flags);
    const unsigned wait = BEACON_STATUS_ADDR + offsetof(struct beacon_status, reserved);
    const unsigned armed = BEACON_STATUS_ADDR + offsetof(struct beacon_status, armed);
    reset(); open_view();
    memset(&dashboard_in, 0, sizeof dashboard_in);
    dashboard_in.runner_valid = dashboard_in.armed = dashboard_in.rx_valid = dashboard_in.gps_valid = 1;
    w32(armed, 1);
    dashboard_in.rx_state = 1; dashboard_in.now_ms = 50000; dashboard_in.next_ms = 80000;
    w32(BEACON_STATUS_ADDR + offsetof(struct beacon_status_timed, now_ms), 50000);
    aprs_ui_page(page);
    /* Main page: status title over Last Heard; Auto and Beacon are buttons. */
    assert(page_row(0, "LAST HEARD ") && page_row(2, "  No stations heard yet"));
    assert(page_row(6, "                          ") && details_visible());
    assert(EDITOR->displayed_auto == 'D' && EDITOR->displayed_beacon == 'N');
    assert(buttons.focus == 1 && buttons.auto_state == ADL_AUTO_ON && !strcmp(buttons.count, "0:30"));
    assert(buttons.beacon_state == ADL_BEACON_READY && !strcmp(buttons.info[0], "TX A") && !strcmp(buttons.info[1], "0 sent"));
    w32(armed, 0); aprs_ui_test_ram[BEACON_STATUS_ADDR + offsetof(struct beacon_status, phase)] = BEACON_PHASE_FAULT;
    aprs_ui_page(page); assert(buttons.auto_state == ADL_AUTO_FAULT && EDITOR->displayed_auto == 'A');
    key(0x1d, 4); assert(!aprs_ui_action(0x21) && aprs_ui_test_ram[0x1c3f8] == 'A'); /* press clears + arms */
    aprs_ui_test_ram[0x1c3f8] = 0; release();
    aprs_ui_test_ram[BEACON_STATUS_ADDR + offsetof(struct beacon_status, phase)] = BEACON_PHASE_IDLE;
    w32(armed, 1);
    HEARD->count = 2;
    strcpy(HEARD->entries[0].call, "K7ABC-9"); HEARD->entries[0].time_ms = 20000;
    strcpy(HEARD->entries[1].call, "NI7O"); HEARD->entries[1].time_ms = 0;
    aprs_ui_page(page);
    assert(page_row(2, "  K7ABC-9   30s ") && page_row(3, "  NI7O      50s "));
    assert(page_row(4, "                          ")); /* no GPS: no invented range */
    aprs_settings_state()->active.band = 1;
    aprs_ui_page(page); assert(page_row(0, "LAST HEARD ") && !strcmp(buttons.info[0], "TX B"));
    dashboard_in.pending = 1; dashboard_in.wait_reason = 2; aprs_ui_page(page);
    assert(page_row(0, "ARMED B  WAIT GPS")); dashboard_in.pending = 0;  /* waits take the title */
    /* The knob and arrows walk Auto, Beacon, then the stations. */
    aprs_ui_test_ram[0x12049] = 2; aprs_ui_tick(); assert(EDITOR->selected == MAIN_STATIONS);
    aprs_ui_page(page); assert(page_row(2, "> K7ABC-9") && !buttons.focus);
    key(0x1d, 4); assert(!aprs_ui_action(0x21) && EDITOR->page == EDITOR_HEARD_DETAIL); release();
    aprs_ui_page(page); assert(page_row(0, "K7ABC-9") && !aprs_ui_test_ram[0x1c3f8]);
    key(0x1d, 8); assert(!aprs_ui_action(0x21) && EDITOR->page == EDITOR_STATUS && EDITOR->selected == MAIN_STATIONS);
    release();
    /* A new station keeps the highlight on the same entry. */
    memmove(&HEARD->entries[1], &HEARD->entries[0], 2 * sizeof HEARD->entries[0]); HEARD->count = 3;
    strcpy(HEARD->entries[0].call, "W7NEW"); aprs_ui_page(page);
    assert(EDITOR->selected == MAIN_STATIONS + 1 && page_row(3, "> K7ABC-9"));
    /* Settings carries Status details now. */
    key(0x1d, 1); assert(!aprs_ui_action(0x21) && EDITOR->page == EDITOR_SETTINGS); release();
    EDITOR->selected = FIELD_STATUS; aprs_ui_page(page);
    key(0x1d, 4); assert(!aprs_ui_action(0x21) && EDITOR->page == EDITOR_DETAILS); release();
    /* Status details leaves the dashboard counters and owns only rows 1 and 6. */
    memcpy(page + PAGE_HDR, "DASHBOARD ROW 0", 15);
    EDITOR->page = EDITOR_DETAILS; aprs_ui_page(page);
    assert(page_row(0, "DASHBOARD ROW 0") && page_row(1, "APRS MENU / BACK: STATUS"));
    assert(page_row(6, "                          ") && details_visible());
    key(0x1d, 8); assert(!aprs_ui_action(0x21));
    assert(EDITOR->page == EDITOR_SETTINGS && EDITOR->selected == FIELD_STATUS);
    release();
    /* Home key label: plain APRS; '!' only while radio setup holds a due beacon. */
    screen(0, 0); release(); assert(!STATE->owned);
    aprs_settings_state()->active.band = 0;
    w32(armed, 1); aprs_ui_tick(); assert(badge_mark == ' ');
    w16(flags, BEACON_PENDING); w16(wait, WAIT_CHANNEL); aprs_ui_tick(); assert(badge_mark == ' ');
    w16(wait, WAIT_BAND); aprs_ui_tick(); assert(badge_mark == '!');
    w16(wait, WAIT_FREQUENCY); aprs_ui_tick(); assert(badge_mark == '!');
    w32(armed, 0); aprs_ui_tick(); assert(badge_mark == ' '); /* stale pending, disarmed */
    w16(flags, BEACON_PENDING | BEACON_MANUAL); aprs_ui_tick(); assert(badge_mark == '!');
    w16(flags, 0); aprs_ui_tick(); assert(badge_mark == ' ');
}
/* Receiver ring at 0x1B700 ("ARX1"), slots of struct afsk_frame. */
static unsigned ring_written;
static void ring_put(const uint8_t *frame, unsigned size)
{
    const uint32_t base = 0x18000u, stride = sizeof(struct afsk_frame);
    uint32_t at = base + (ring_written % AFSK_SLOTS) * stride;
    w32(0x1b700, 0x41525831u); w32(0x1b700 + 0x24, base);
    aprs_ui_test_ram[at] = (uint8_t)(size >> 8); aprs_ui_test_ram[at + 1] = (uint8_t)size;
    aprs_ui_test_ram[at + 2] = (uint8_t)(ring_written >> 8); aprs_ui_test_ram[at + 3] = (uint8_t)ring_written;
    memcpy(aprs_ui_test_ram + at + 4, frame, size);
    w32(0x1b700 + 0x28, ++ring_written);
}
static unsigned frame(uint8_t *out, const char *src, unsigned ssid, int digi)
{
    static const char *const calls[3] = {"APRS", 0, "W7ACC"};
    unsigned n = 0, a, i;
    for (a = 0; a < (digi ? 3u : 2u); ++a) {
        const char *c = a == 1 ? src : calls[a];
        for (i = 0; i < 6; ++i) out[n + i] = (uint8_t)((i < strlen(c) ? c[i] : ' ') << 1);
        out[n + 6] = (uint8_t)(0x60 | (a == 1 ? ssid : a == 2 ? 10u : 0u) << 1 |
                               (a == 2 ? 0x80u : 0u) | (a == (digi ? 2u : 1u) ? 1u : 0u));
        n += 7;
    }
    out[n++] = 3; out[n++] = 0xf0;
    memcpy(out + n, ">hello", 6);
    return n + 6;
}
static void test_side_events(void)
{
    const unsigned now = BEACON_STATUS_ADDR + offsetof(struct beacon_status_timed, now_ms);
    const unsigned flags = BEACON_STATUS_ADDR + offsetof(struct beacon_status, flags);
    const struct aprs_call *own = &aprs_settings_active()->packet.source;
    uint8_t f[64], *rec = aprs_ui_test_ram + ADL_RAM;
    unsigned n, count = HEARD->count;
    /* A new station: listed, and the side inverts for 2.5 s. */
    ring_written = (unsigned)rd32(0x1b700 + 0x28); HEARD->read_index = ring_written;
    n = frame(f, "KF7NEW", 7, 0); ring_put(f, n);
    w32(now, 10000); aprs_ui_tick();
    assert(HEARD->count == count + 1 && side_state.event == ADL_EVENT_STATION);
    w32(now, 12600); aprs_ui_tick(); assert(side_state.event == ADL_EVENT_NONE);
    /* Our own frame via W7ACC-10: never listed, "Beacon heard" event. */
    n = frame(f, own->call, own->ssid, 1); ring_put(f, n);
    w32(now, 13000); aprs_ui_tick();
    assert(HEARD->count == count + 1 && side_state.event == ADL_EVENT_HEARD);
    assert(!strcmp(side_state.heard_by, "W7ACC-10"));
    assert(memmem(rec, ADL_SIZE, "W7ACC-10", 8) && memmem(rec, ADL_SIZE, "Beacon heard", 12));
    w32(now, 16600); aprs_ui_tick(); assert(side_state.event == ADL_EVENT_NONE);
    /* Beacon held on band focus: the bar says so and taps stay stock. */
    dashboard_in.armed = 1; dashboard_in.pending = 1; dashboard_in.wait_reason = WAIT_BAND;
    dashboard_in.now_ms = 17000; dashboard_in.pending_since_ms = 17000u - 240000u;
    w16(flags, BEACON_PENDING);
    w32(now, 17000); aprs_ui_tick();
    assert(side_state.warn && memmem(rec, ADL_SIZE, "Select B to send  4m", 20));
    mapped = 0x55; key(3, 0x24);
    assert(aprs_ui_action(0x21) == mapped && !STATE->pending_open);
    release();
    dashboard_in.pending = 0; w16(flags, 0);
}
static void test_side(void)
{
    const unsigned now = BEACON_STATUS_ADDR + offsetof(struct beacon_status_timed, now_ms);
    uint8_t *page = aprs_ui_test_ram + 0xd1c, *rec = aprs_ui_test_ram + ADL_RAM;
    reset();
    memset(&dashboard_in, 0, sizeof dashboard_in);
    dashboard_in.runner_valid = dashboard_in.rx_valid = dashboard_in.gps_valid = 1;
    dashboard_in.rx_state = 1;
    aprs_ui_test_ram[0xc94 + 0x68] = 0x40;           /* dual-watch */
    memcpy(aprs_ui_test_ram + 0x12038, "125000", 6);  /* a 1.25 head: no side, no claim */
    w32(0x670 + 0x20, 144390000u); aprs_settings_state()->active.band = 1;
    w32(now, 900); aprs_ui_tick();
    assert(rec[0] == 0 && !side_state.shown);
    w32(0x670 + 0x20, 0);
    memcpy(aprs_ui_test_ram + 0x12038, "126000", 6);
    aprs_settings_state()->active.band = 1;          /* APRS on band B */
    w32(now, 1000); aprs_ui_tick();
    assert(rec[0] == 0 && !side_state.shown);        /* B not on 144.390 yet */
    w32(0x670 + 0x20, 144390000u);
    w32(now, 1300); aprs_ui_tick();
    assert(rec[0] == 'A' && rec[1] == 'D' && rec[3] == ADL_SCREEN_HOME && side_state.shown);
    assert((rec[6] | rec[7] << 8) == adl_crc(rec, rec[5]) && (aprs_ui_test_ram[0x12423] & 1));
    assert(rec[ADL_HEADER] == ADL_CLEAR && (rec[ADL_HEADER + 1] | rec[ADL_HEADER + 2] << 8) == 160);
    /* Unchanged content is not rewritten. */
    aprs_ui_test_ram[0x12423] = 0;
    w32(now, 1700); aprs_ui_tick();
    assert(!(aprs_ui_test_ram[0x12423] & 1));
    /* A tap on the other half stays stock; a tap on the APRS half opens the page. */
    mapped = 0x77;
    key(3, 0x0d); assert(aprs_ui_action(0x21) == mapped && !STATE->pending_open); release();
    key(3, 0x24); assert(!aprs_ui_action(0x21) && STATE->pending_open == 2);
    assert(!aprs_ui_action(0x22));                   /* the hold is consumed too */
    aprs_ui_tick(); assert(pushes == 1 && STATE->owned && !side_state.shown);
    release();
    /* Our Version page carries the panel list; an unowned one clears it. */
    memcpy(aprs_ui_test_ram + 0x12038, "126000", 6);
    page[0] = 9; page[1] = 85;
    aprs_ui_page(page);
    assert(ui_panel_kind(page) == PANEL_LIST && !ui_panel_action(page)); /* buttons drawn by MAIN */
    assert(rec[0] == 'A' && rec[3] == ADL_SCREEN_PANEL);
    screen(0, 0); release(); assert(!STATE->owned);
    /* The radio's own Version page (unowned) becomes About on a 1.26 head. */
    memcpy(aprs_ui_test_ram + 0x480, "1.63-E00", 8);
    screen(0x56, 1); aprs_ui_page(page);
    assert(rec[0] == 'A' && rec[3] == ADL_SCREEN_PANEL && ui_panel_kind(page) == PANEL_DETAIL &&
           !ui_panel_action(page) && !STATE->owned);
    {
        unsigned found = 0, i;
        for (i = ADL_HEADER; i + 13u < ADL_HEADER + rec[5]; ++i)
            found |= !memcmp(rec + i, "MAIN 1.63   HEAD 1.26", 21);
        assert(found);
    }
    aprs_ui_test_ram[0x12423] = 0; aprs_ui_page(page);
    assert(!(aprs_ui_test_ram[0x12423] & 1));          /* unchanged About is not resent */
    memcpy(aprs_ui_test_ram + 0x12038, "125000", 6);   /* older head: stock Version page */
    aprs_ui_page(page); assert(rec[0] == 0 && ui_panel_kind(page) == PANEL_STOCK);
    memcpy(aprs_ui_test_ram + 0x12038, "126000", 6);
    /* Back on home the side is composed again, replacing the panel list. */
    screen(0, 0); aprs_ui_test_ram[0xce9] = 3; w32(now, 2500); aprs_ui_tick();
    assert(rec[0] == 'A' && rec[3] == ADL_SCREEN_HOME);
    /* Untuned while on home: cleared. Off home: never touched. */
    w32(0x670 + 0x20, 146520000u); w32(now, 3000); aprs_ui_tick();
    assert(rec[0] == 0 && !side_state.shown);
    memset(rec, 0x5a, ADL_SIZE);
    screen(0x21, 0); w32(0x670 + 0x20, 144390000u); w32(now, 4000); aprs_ui_tick();
    assert(rec[0] == 0x5a && rec[ADL_SIZE - 1] == 0x5a);
    screen(0, 0); memset(rec, 0, ADL_SIZE); w32(now, 5000); aprs_ui_tick();
    assert(rec[0] == 'A' && side_state.event == ADL_EVENT_NONE);
    /* Stock rebuilds no longer clear +0x340 (patched), so leaving home clears
     * our home list; a panel list is left to aprs_ui_page. */
    aprs_ui_test_ram[0x12423] = 0;
    screen(0x21, 0); w32(now, 5500); aprs_ui_tick();
    assert(rec[0] == 0 && !side_state.shown && (aprs_ui_test_ram[0x12423] & 1));
    rec[0] = 'A'; rec[3] = ADL_SCREEN_PANEL; w32(now, 6000); aprs_ui_tick();
    assert(rec[0] == 'A');
    screen(0, 0); w32(now, 6500); aprs_ui_tick();
    assert(rec[0] == 'A' && rec[3] == ADL_SCREEN_HOME && side_state.shown);
    test_side_events();
}

/* MENU > APRS: the top MENU labels our item APRS on a 1.27 head; opening the
 * Version screen from the top MENU adopts it on Settings; Back returns. */
static void test_menu(void)
{
    uint8_t *ram = aprs_ui_test_ram;
    unsigned i;
    reset();
    /* Top MENU working list: 21 stock items then ours at index 21. */
    for (i = 0; i < 21; ++i) { ram[0x11068 + 3*i] = 1; ram[0x11068 + 3*i + 2] = (uint8_t)(i + 3); }
    ram[0x11068 + 63] = 1; ram[0x11068 + 64] = 0; ram[0x11068 + 65] = 0x56;
    ram[0xbf27] = 22; ram[0xbf21] = 16; ram[0xbf25] = 8;   /* count, page top, per page */
    for (i = 0; i < 8; ++i) { ram[0xd24 + 4*i] = 1; ram[0xd24 + 4*i + 1] = (uint8_t)(i + 18); }
    ram[0xd24 + 4*5] = 1; ram[0xd24 + 4*5 + 1] = 0x55; ram[0xd24 + 4*5 + 2] = 0;   /* our cell */
    memcpy(ram + 0x12038, "126000", 6);
    assert(aprs_menu_page(41, 0, 0, 0) == 42 && menu_builds == 1);
    assert(ram[0xd24 + 21] == 0x55);                  /* 1.26 head: no APRS row, untouched */
    memcpy(ram + 0x12038, "127000", 6);
    (void)aprs_menu_page(1, 0, 0, 0);
    assert(ram[0xd24 + 21] == 1 && ram[0xd24 + 17] == 22); /* only our cell */
    ram[0xbf21] = 0; ram[0xd24 + 21] = 0x55; (void)aprs_menu_page(1, 0, 0, 0);
    assert(ram[0xd24 + 21] == 0x55);                  /* our item is off this page */
    /* Opening Version from Others > Information stays About. */
    ram[0x13987] = 0; ram[0x13988] = 0; ram[0x1398b] = 0; ram[0x1398c] = 0x54;
    screen(0x56, 2); ram[0xce9] = 0x1d; aprs_ui_tick();
    assert(!STATE->owned);
    /* From the top MENU (screen 1 under it): adopt on Settings, never arm. */
    ram[0x1398c] = 1;
    ram[0xd1c] = 9; ram[0xd1d] = 85; ram[0xd1e] = 0;
    aprs_ui_page(ram + 0xd1c);                       /* the first page build adopts: no About frame */
    assert(STATE->owned && STATE->open_depth == 2 && MENU_FROM_TOP(STATE) && EDITOR->page == EDITOR_SETTINGS);
    assert(!ram[0x1c3f8] && STATE->controls.open && !memcmp(ram + 0xd1c + PAGE_HDR, "SETTINGS", 8));
    assert(ram[ADL_RAM + 3] == ADL_SCREEN_PANEL && ui_panel_kind(ram + 0xd1c) == PANEL_LIST);
    /* Back on Settings is stock's (pops to MENU); then we let go. */
    key(0x1d, 8); assert(aprs_ui_action(0x21) == mapped && EDITOR->page == EDITOR_SETTINGS); release();
    screen(1, 1); ram[0xce9] = 6; aprs_ui_tick();
    assert(!STATE->owned && !MENU_FROM_TOP(STATE));
    /* MENU on Settings opened from MENU is stock too; inside a value edit it
     * still keeps the edit. */
    ram[0x1398c] = 1; screen(0x56, 2); ram[0xce9] = 0x1d; aprs_ui_tick(); assert(STATE->owned);
    release(); aprs_ui_page(ram + 0xd1c);          /* the selecting press lifts first */
    key(0x1d, 1); assert(aprs_ui_action(0x21) == mapped && EDITOR->page == EDITOR_SETTINGS); release();
    EDITOR->selected = 10; key(0x1d, 4); assert(!aprs_ui_action(0x21) && EDITOR->page == EDITOR_VALUE); release();
    aprs_ui_page(ram + 0xd1c);
    key(0x1d, 1); assert(!aprs_ui_action(0x21) && EDITOR->page == EDITOR_SETTINGS); release();
}
int main(void)
{
    uint8_t *title_page = aprs_ui_test_ram + 0xd1c;
    reset(); open_view();
    title_page[0] = 9; title_page[1] = 85;
    aprs_ui_page(title_page);
    assert(ui_panel_kind(title_page) == PANEL_LIST); /* no head identity yet: no on-screen OK */
    EDITOR->page = EDITOR_HEARD_DETAIL;
    aprs_ui_page(title_page);
    assert(ui_panel_kind(title_page) == PANEL_DETAIL);
    EDITOR->page = EDITOR_VALUE;
    aprs_ui_page(title_page);
    assert(ui_panel_kind(title_page) == PANEL_EDITOR);
    EDITOR->page = EDITOR_STATUS;
    screen(0x56, 2);  /* An overlay may have pushed its own Version page. */
    aprs_ui_page(title_page);
    assert(!title_page[6] && !title_page[7]);
    screen(0x56, 1); aprs_ui_page(title_page);
    assert(title_page[6] == APRS_HEAD_TITLE_TAG_LO && title_page[7] == APRS_HEAD_TITLE_TAG_HI);
    screen(0, 0); release(); aprs_ui_page(title_page);
    assert(!title_page[6] && !title_page[7]);

    reset(); open_view(); mapped = 0x90;
    title_page[0] = 9; title_page[1] = 85;
    memcpy(aprs_ui_test_ram + 0x12038, "124000", 6);
    aprs_ui_page(title_page);
    assert(ui_panel_action(title_page) == PANEL_NO_ACTION);
    key(0x1d, PANEL_CONFIRM_KEY);
    assert(aprs_ui_action(0x21) == mapped && EDITOR->page == EDITOR_STATUS);
    release();
    /* A 1.25 head draws no buttons: their touch zones stay stock. */
    memcpy(aprs_ui_test_ram + 0x12038, "125000", 6);
    aprs_ui_page(title_page);
    key(0x1d, PANEL_CONFIRM_KEY); assert(aprs_ui_action(0x21) == mapped && !aprs_ui_test_ram[0x1c3f8]); release();
    key(0x1d, 0x0a); assert(aprs_ui_action(0x21) == mapped && !aprs_ui_test_ram[0x1c3f8]); release();
    /* On 1.26 the bottom-right zone is Beacon and the top-right zone is Auto. */
    memcpy(aprs_ui_test_ram + 0x12038, "126000", 6);
    w32(BEACON_STATUS_ADDR + offsetof(struct beacon_status_timed, now_ms), 5000);
    aprs_ui_page(title_page);
    assert(ui_panel_kind(title_page) == PANEL_LIST && ui_panel_action(title_page) == PANEL_NO_ACTION);
    key(0x1d, PANEL_CONFIRM_KEY);
    assert(!aprs_ui_action(0x21) && aprs_ui_test_ram[0x1c3f8] == 'N' && EDITOR->selected == MAIN_SEND);
    assert(!aprs_ui_action(0x22) && STATE->commands == 1); aprs_ui_test_ram[0x1c3f8] = 0; release();
    aprs_ui_page(title_page); assert(buttons.beacon_state == ADL_BEACON_SENT && !EDITOR->displayed_beacon);
    key(0x1d, PANEL_CONFIRM_KEY); assert(!aprs_ui_action(0x21) && !aprs_ui_test_ram[0x1c3f8]); release(); /* "SENT" */
    w32(BEACON_STATUS_ADDR + offsetof(struct beacon_status_timed, now_ms), 8001);
    aprs_ui_page(title_page); assert(buttons.beacon_state == ADL_BEACON_READY && EDITOR->displayed_beacon == 'N');
    key(0x1d, 0x0a); assert(!aprs_ui_action(0x21) && aprs_ui_test_ram[0x1c3f8] == 'A' && EDITOR->selected == MAIN_AUTO);
    aprs_ui_test_ram[0x1c3f8] = 0; release();
    key(0x1d, 1); assert(!aprs_ui_action(0x21) && EDITOR->page == EDITOR_SETTINGS); release();
    memcpy(aprs_ui_test_ram + 0x12038, "125000", 6);
    aprs_ui_page(title_page);
    assert(ui_panel_action(title_page) == PANEL_SELECT);
    assert(!aprs_ui_test_ram[0x1c3f8]); /* Settings cannot arm or send a beacon. */
    EDITOR->selected = 10;
    key(0x1d, PANEL_CONFIRM_KEY);
    assert(!aprs_ui_action(0x21) && EDITOR->page == EDITOR_VALUE);
    release(); aprs_ui_page(title_page);
    assert(ui_panel_action(title_page) == PANEL_APPLY);
    key(0x1d, PANEL_CONFIRM_KEY);
    assert(!aprs_ui_action(0x21) && EDITOR->page == EDITOR_SETTINGS);
    assert(!aprs_ui_test_ram[0x1c3f8]);

    reset(); open_view(); mapped = 0x90;
    key(0x1d, 4); assert(!aprs_ui_action(0x21));
    assert(aprs_ui_test_ram[0x1c3f8] == 'A' && STATE->commands == 1);
    aprs_ui_test_ram[0x1c3f8] = 0;
    assert(!aprs_ui_action(0x22) && !aprs_ui_action(0x21));
    assert(!aprs_ui_test_ram[0x1c3f8] && STATE->commands == 1);
    release();
    /* The action shown is authoritative: host disarm cannot turn DISARM into ARM. */
    w32(BEACON_STATUS_ADDR + offsetof(struct beacon_status, armed), 1);
    aprs_ui_page(aprs_ui_test_ram+0xd1c); assert(EDITOR->displayed_auto == 'D');
    w32(BEACON_STATUS_ADDR + offsetof(struct beacon_status, armed), 0);
    key(0x1d, 4); assert(!aprs_ui_action(0x21));
    assert(aprs_ui_test_ram[0x1c3f8] == 'D');
    aprs_ui_test_ram[0x1c3f8] = 0; release();
    /* An overridden/unfinished display cannot issue commands while owned. */
    aprs_ui_test_ram[0xd1c + PAGE_HDR + PAGE_COLS] = 'X';
    key(0x1d, 4); assert(!aprs_ui_action(0x21) && !aprs_ui_test_ram[0x1c3f8]);
    release(); aprs_ui_page(aprs_ui_test_ram+0xd1c);
    w32(0x1c3f0, 0); key(0x1d, 4); assert(!aprs_ui_action(0x21) && !aprs_ui_test_ram[0x1c3f8]);
    /* Back/MENU/PTT/other actions pass through; leaving never disarms or arms. */
    key(0x1d, 8); assert(aprs_ui_action(0x21) == mapped);
    screen(0, 0); release(); assert(!STATE->owned && !STATE->controls.open);
    assert(!aprs_ui_test_ram[0x1c3f8]);

    /* A stock screen pushed OVER ours is not the operator leaving: TX did this.
     * Suspend, keep ownership, publish no command, draw nothing. */
    reset(); open_view(); mapped = 0x90;
    screen(0x21, 2); release();
    assert(STATE->owned && STATE->suspended && STATE->suspends == 1 && STATE->resumes == 0);
    assert(STATE->displayed_command == 0);
    assert(STATE->last_screen == 0x21 && STATE->last_depth == 2);
    memset(aprs_ui_test_ram+0xd1c, 'Z', PAGE_BYTES);
    aprs_ui_page(aprs_ui_test_ram+0xd1c);
    assert(aprs_ui_test_ram[0xd1c] == 'Z');       /* no paint under the overlay */
    key(0x1d, 4);
    assert(aprs_ui_action(0x21) == mapped && !aprs_ui_test_ram[0x1c3f8]); /* stock's QUICK */
    release();
    /* The overlay pops back to our page: resume without re-opening anything. */
    screen(0x56, 1); release();
    assert(STATE->owned && !STATE->suspended && STATE->resumes == 1 && pushes == 1 && STATE->opens == 1);
    aprs_ui_page(aprs_ui_test_ram+0xd1c); assert(EDITOR->displayed_auto == 'A');
    key(0x1d, 4); assert(!aprs_ui_action(0x21) && aprs_ui_test_ram[0x1c3f8] == 'A');
    aprs_ui_test_ram[0x1c3f8] = 0; release();
    /* A screen replaced in place (same depth) is a real leave, not an overlay. */
    screen(0x21, 1); release();
    assert(!STATE->owned && !STATE->suspended && !STATE->controls.open);
    /* A 0x56 that reappears at a DIFFERENT depth is not the entry we opened
     * (stock can push its own Version page), so it must never be adopted. */
    reset(); open_view();
    screen(0x21, 2); release();
    assert(STATE->owned && STATE->suspended);
    screen(0x56, 2); release();                 /* deeper than our push */
    assert(!STATE->owned && !STATE->suspended && STATE->resumes == 0 && !STATE->controls.open);
    reset(); open_view();
    screen(0x21, 2); release();
    assert(STATE->owned && STATE->suspended);
    screen(0x56, 0); release();                 /* shallower than our push */
    assert(!STATE->owned && !STATE->suspended && STATE->resumes == 0 && !STATE->controls.open);
    reset(); open_view();                        /* never-suspended mismatch */
    screen(0x56, 2); release();
    assert(!STATE->owned && !STATE->suspended && STATE->resumes == 0 && !STATE->controls.open);
    /* Suspended, then the whole stack unwinds past ours: also a leave. */
    reset(); open_view(); screen(0x22, 3); release();
    assert(STATE->owned && STATE->suspended && STATE->last_screen == 0x22);
    screen(2, 0); release();
    assert(!STATE->owned && !STATE->suspended && !STATE->controls.open);

    /* The original stock mapper always executes, and nonzero assignments survive. */
    reset(); key(3, 0x17);
    for (mapped = 1; mapped < 512; ++mapped) assert(aprs_ui_action(0x21) == mapped);
    assert(maps == 511 && !STATE->pending_open && !pushes);
    for (unsigned cls = 1; cls <= 4; ++cls) {
        reset(); aprs_ui_test_ram[0xce9] = (uint8_t)cls;
        key((uint8_t)cls, 0x17);
        (void)aprs_ui_action(0x21);
        aprs_ui_tick();
        assert(STATE->owned && STATE->opens == 1);
    }

    reset(); aprs_ui_test_ram[0x139d7] = 5; key(3, 0x17);
    assert(!aprs_ui_action(0x21) && !STATE->pending_open);
    reset(); key(3, 0x17); aprs_ui_action(0x21);
    aprs_ui_test_ram[0x13984] = 1; aprs_ui_tick(); assert(!pushes && !STATE->controls.open);
    reset(); key(3, 0x17); aprs_ui_test_ram[0x12046] = aprs_ui_test_ram[0x12047] = 0;
    assert(!aprs_ui_action(0x21) && !STATE->pending_open); /* stale latch */
    reset(); push_fails = 1; key(3, 0x17); aprs_ui_action(0x21); aprs_ui_tick();
    assert(pushes == 1 && !STATE->owned && !STATE->controls.open);
    reset(); open_view(); mapped = 0x90; key(0x1d, 4);
    /* A hold without a qualified press never arms; it is intentionally consumed. */
    assert(!aprs_ui_action(0x22) && !aprs_ui_test_ram[0x1c3f8]);
    aprs_ui_test_ram[0x12003] = 8;
    assert(aprs_ui_action(0x21) == mapped && !aprs_ui_test_ram[0x1c3f8]);
    key(0x1d, 4); aprs_ui_test_ram[0x12047] = 8;
    assert(aprs_ui_action(0x21) == mapped && !aprs_ui_test_ram[0x1c3f8]);
    release(); key(0x1d, 4);
    aprs_ui_test_ram[0xd1c + PAGE_HDR + PAGE_COLS] = 'C';
    assert(!aprs_ui_action(0x21) && !aprs_ui_test_ram[0x1c3f8]); /* paint pending */
    /* Beacon Now is a distinct N command, one step from Auto. */
    reset();open_view();key(0x1d,7);assert(!aprs_ui_action(0x21) && EDITOR->selected==MAIN_SEND);
    assert(!aprs_ui_test_ram[0x1c3f8]);
    release();aprs_ui_page(aprs_ui_test_ram+0xd1c);key(0x1d,4);
    assert(!aprs_ui_action(0x21) && aprs_ui_test_ram[0x1c3f8]=='N');
    assert(EDITOR->page==EDITOR_STATUS && !aprs_ui_test_ram[BEACON_STATUS_ADDR+11]);
    aprs_ui_test_ram[0x1c3f8]=0;
    assert(!aprs_ui_action(0x22) && !aprs_ui_test_ram[0x1c3f8]);
    /* MENU goes straight to Settings without arming. */
    release();aprs_ui_page(aprs_ui_test_ram+0xd1c);key(0x1d,1);aprs_ui_action(0x21);release();
    assert(EDITOR->page==EDITOR_SETTINGS && !aprs_ui_test_ram[0x1c3f8]);
    aprs_ui_test_ram[0x12049]=FIELD_APPLY;aprs_ui_tick();assert(EDITOR->selected==FIELD_APPLY);
    EDITOR->selected=FIELD_APPLY;aprs_settings_state()->draft.interval_s=420;
    w32(BEACON_STATUS_ADDR+offsetof(struct beacon_status,armed),1);
    aprs_ui_page(aprs_ui_test_ram+0xd1c);key(0x1d,4);aprs_ui_action(0x21);release();
    assert(aprs_settings_state()->active.interval_s==180); /* armed draft cannot apply */
    w32(BEACON_STATUS_ADDR+offsetof(struct beacon_status,armed),0);
    aprs_ui_page(aprs_ui_test_ram+0xd1c);key(0x1d,4);aprs_ui_action(0x21);release();
    assert(aprs_settings_state()->active.interval_s==420);
    reset(); open_view();
    key(0x1d, 1); assert(!aprs_ui_action(0x21));
    release(); aprs_ui_page(aprs_ui_test_ram+0xd1c);
    key(0x1d, 7); assert(!aprs_ui_action(0x21));
    assert(EDITOR->selected == 1);
    assert(!aprs_ui_action(0x22) && EDITOR->selected == 1);
    release();
    key(0x1d, 6); assert(!aprs_ui_action(0x21));
    assert(EDITOR->selected == 0 && !STATE->commands);

    reset(); open_view(); mapped = 0x90;
    test_module_on = 1;
    w32(TICK_ADDR, 0x76543210u);
    key(0x1d, 4);
    assert(aprs_ui_action(0x21) == mapped && !module_calls);
    release();
    aprs_ui_page(aprs_ui_test_ram + 0xd1c);
    assert(aprs_ui_test_ram[0xd1c + PAGE_HDR] == 'U');
    assert(!memcmp(aprs_ui_test_ram + 0xd1c + PAGE_HDR + PAGE_COLS,
                   MODULE_UI_MARKER, sizeof MODULE_UI_MARKER - 1u));
    key(0x1d, 4);
    assert(aprs_ui_action(0x21) == 0 && module_calls == 2);
    assert(module_event == MODULE_UI_STATUS && module_value == 0x76543210);
    assert(aprs_ui_action(0x22) == 0 && module_calls == 2);
    assert(!aprs_ui_test_ram[0x1c3f8] && !STATE->commands);
    release(); key(0x1d, 7);
    assert(aprs_ui_action(0x21) == 0 && module_calls == 3);
    assert(module_event == MODULE_UI_NEXT && module_value == 1);
    release();
    aprs_ui_test_ram[0x12049] = 253;
    aprs_ui_tick();
    assert(module_calls == 4 && module_event == MODULE_UI_PREVIOUS && module_value == 3);
    key(0x1d, 8);
    assert(aprs_ui_action(0x21) == mapped && module_calls == 5);
    screen(0x21, 2); release(); key(0x1d, 4);
    assert(aprs_ui_action(0x21) == mapped && module_calls == 5);
    screen(0x56, 1); release();
    test_module_on = 0;
    aprs_ui_page(aprs_ui_test_ram + 0xd1c);
    key(0x1d, 4);
    assert(aprs_ui_action(0x21) == 0 && aprs_ui_test_ram[0x1c3f8] == 'A');
    assert(module_calls == 5);

    test_monitor();
    test_side();
    test_menu();
    puts("APRS target UI: deferred stock navigation, displayed explicit commands, key consumption, "
         "repeats, stock-overlay suspension/resume at exact depth and leave guards passed");
    return 0;
}
