/* Host test engine for the MAIN APRS UI (Tier 2 simulated E2E).
 *
 * Includes target/ui/aprs_target.c directly, like target/ui/test_aprs_target.c,
 * and supplies the same host callbacks plus a small exported C ABI that
 * tools/headsim/main_ui.py drives through ctypes.  State lives in the
 * fake 128 KB RAM at aprs_ui_test_ram; no real hardware addresses are
 * touched.  The test suite compiles it into a fresh temp directory per run.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "aprs_target.c"
#include "test_stock_model.h"

uint8_t aprs_ui_test_ram[0x20000] __attribute__((aligned(4)));

static struct test_stock_model stock_model;
#define mapped stock_model.mapped
#define pushes stock_model.pushes
#define pops stock_model.pops
#define menu_builds stock_model.menu_builds
#define tune_calls stock_model.tune_calls
#define hold_feedback stock_model.hold_feedback
static char badge_mark = ' ';
static int dial_steps[2];
#define A_RX channel_rx(0)
#define A_WORK channel_work(0)

static void w32_ram(unsigned a, uint32_t n)
{
    unsigned i;
    for (i = 0; i < 4; ++i) aprs_ui_test_ram[a + i] = (uint8_t)(n >> (24 - i * 8));
}
static void w16_ram(unsigned a, unsigned n)
{
    aprs_ui_test_ram[a] = (uint8_t)(n >> 8);
    aprs_ui_test_ram[a + 1] = (uint8_t)n;
}
static uint32_t r32_ram(unsigned a)
{
    return (uint32_t)aprs_ui_test_ram[a] << 24 | (uint32_t)aprs_ui_test_ram[a + 1] << 16 |
           (uint32_t)aprs_ui_test_ram[a + 2] << 8 | aprs_ui_test_ram[a + 3];
}

const struct ram_ui_module *aprs_ui_test_module(void)
{
    return 0;
}
uint32_t aprs_ui_test_module_input(uint32_t event, int32_t value)
{
    (void)event;
    (void)value;
    return 0;
}
void aprs_ui_test_module_page(uint8_t *buf, struct overlay *overlay)
{
    (void)buf;
    (void)overlay;
}

uint32_t aprs_ui_test_menu_page(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    return test_stock_menu_page(&stock_model, aprs_ui_test_ram, a, b, c, d);
}

void aprs_ui_test_pop(void) { test_stock_pop(&stock_model, aprs_ui_test_ram); }

uint8_t aprs_test_home_keys[5];
void aprs_home_badge_at(char band, unsigned key) { (void)key; badge_mark = band; }

uint32_t aprs_ui_test_map(uint32_t event)
{
    return test_stock_map(&stock_model, event);
}

void aprs_ui_test_push(uint16_t id, uint16_t state)
{
    test_stock_push(&stock_model, aprs_ui_test_ram, id, state);
}

int aprs_test_dial_take(unsigned b)
{
    int delta = b < 2 ? dial_steps[b] : 0;
    if (b < 2) dial_steps[b] = 0;
    return delta;
}

void aprs_test_tune_band(unsigned b, uint32_t hz)
{
    test_stock_tune_band(&stock_model, aprs_ui_test_ram, b, hz);
}

void aprs_dashboard_input(struct aprs_view_input *out)
{
    test_stock_dashboard_input(&stock_model, aprs_ui_test_ram, out);
}

static void reset_menu_fixture(void)
{
    static const unsigned rows[5] = {150, 145, 45, 48, 49};
    unsigned i;
    for (i = 0; i < 21; ++i) {
        unsigned id = (i < 16) ? (unsigned)((i % 10) + 2) : rows[i - 16] + 1u;
        aprs_ui_test_ram[0x11068u + 3u * i] = 1;
        aprs_ui_test_ram[0x11068u + 3u * i + 1] = (uint8_t)(id >> 8);
        aprs_ui_test_ram[0x11068u + 3u * i + 2] = (uint8_t)id;
    }
    aprs_ui_test_ram[0x11068u + 3u * 21] = 1;
    aprs_ui_test_ram[0x11068u + 3u * 21 + 1] = 0;
    aprs_ui_test_ram[0x11068u + 3u * 21 + 2] = 0x56;
    aprs_ui_test_ram[0x11068u + 3u * 22] = 1;
    aprs_ui_test_ram[0x11068u + 3u * 22 + 1] = 0;
    aprs_ui_test_ram[0x11068u + 3u * 22 + 2] = MODCHIP_SCREEN;
    w16_ram(0xbf26u, 23);
    w16_ram(0xbf22u, 22);
    w16_ram(0xbf20u, 16);
    w16_ram(0xbf24u, 8);
    w16_ram(0xbf1eu, 22);
}

/* ---- exported ABI ------------------------------------------------------ */

void eui_reset(void)
{
    memset(aprs_ui_test_ram, 0, 0x20000);
    mapped = 0;
    stock_model.maps = 0;
    pushes = pops = stock_model.push_fails = menu_builds = 0;
    tune_calls = hold_feedback = 0;
    stock_model.dashboard_override = 0;
    dial_steps[0] = dial_steps[1] = 0;
    memset(&stock_model.dashboard, 0, sizeof stock_model.dashboard);
    memset(&side_state, 0, sizeof side_state);
    memset(&buttons, 0, sizeof buttons);
    memset(&modchip, 0, sizeof modchip);
    memset(&mc, 0, sizeof mc);
    memset(&traffic, 0, sizeof traffic);
    test_rssi[0] = test_rssi[1] = 0;
    badge_mark = ' ';
    w32_ram(0x1c3f0u, 0x53564331u);
    w32_ram(BEACON_STATUS_ADDR, BEACON_STATUS_MAGIC);
    aprs_ui_test_ram[BEACON_STATUS_ADDR + offsetof(struct beacon_status, rev) + 1] = BEACON_STATUS_TIMED_REV;
    aprs_ui_test_ram[0xce9] = 3;
    memcpy(aprs_ui_test_ram + 0xe28, "F-3  ", 5);
    memset(aprs_ui_test_ram + 0xe2d, ' ', 25);
    memset(aprs_test_home_keys, 0, sizeof aprs_test_home_keys);
    aprs_ui_test_ram[0x1397b] = 0x80;
    aprs_channel = 0;
    w32_ram(A_WORK, 144390000u);
    test_stock_confirm_band(aprs_ui_test_ram, 0, 144390000u);
    aprs_settings_init();
    aprs_ui_tick();
    reset_menu_fixture();
    aprs_ui_test_ram[0xc94 + 5] = 2;
    aprs_ui_test_ram[0xc94 + 0x440] = 1;
}

uint8_t *eui_ram(void) { return aprs_ui_test_ram; }

void eui_set_head(const char *identity)
{
    memcpy(aprs_ui_test_ram + 0x12038u, identity, 6);
}

void eui_screen(unsigned id, unsigned depth, unsigned cls)
{
    aprs_ui_test_ram[0x13983] = (uint8_t)(id >> 8);
    aprs_ui_test_ram[0x13984] = (uint8_t)id;
    aprs_ui_test_ram[0x139d7] = (uint8_t)depth;
    aprs_ui_test_ram[0xce9] = (uint8_t)cls;
}

void eui_set_focus(unsigned band)
{
    aprs_ui_test_ram[0x1397b] = (uint8_t)(0x8b | ((band & 1u) << 6));
    aprs_ui_test_ram[0xce9] = (uint8_t)(3u + (band & 1u));
}

void eui_set_dualwatch(int on)
{
    if (on) aprs_ui_test_ram[0xc94 + 0x68] |= 0x40;
    else aprs_ui_test_ram[0xc94 + 0x68] &= (uint8_t)~0x40;
}

void eui_set_key(uint32_t value) { mapped = value; }
unsigned eui_pushes(void) { return pushes; }
unsigned eui_pops(void) { return pops; }
unsigned eui_menu_builds(void) { return menu_builds; }
char eui_badge(void) { return badge_mark; }
unsigned eui_tune_calls(void) { return tune_calls; }
void eui_set_hold_feedback(unsigned on) { hold_feedback = on; }

static void key_event(unsigned cls, unsigned code)
{
    aprs_ui_test_ram[0x12046] = aprs_ui_test_ram[0x12002] = (uint8_t)cls;
    aprs_ui_test_ram[0x12047] = aprs_ui_test_ram[0x12003] = (uint8_t)code;
}
void eui_key(unsigned cls, unsigned code) { key_event(cls, code); }
void eui_tick(void) { aprs_ui_tick(); }
uint32_t eui_action(uint32_t event) { return aprs_ui_action(event); }
void eui_release(void)
{
    key_event(0, 0);
    aprs_ui_tick();
}

void eui_set_status(unsigned armed, unsigned phase, unsigned fault, unsigned flags,
                    unsigned wait_reason, unsigned frames, unsigned skipped)
{
    w32_ram(BEACON_STATUS_ADDR + offsetof(struct beacon_status, armed), armed);
    aprs_ui_test_ram[BEACON_STATUS_ADDR + offsetof(struct beacon_status, phase)] = (uint8_t)phase;
    aprs_ui_test_ram[BEACON_STATUS_ADDR + offsetof(struct beacon_status, fault)] = (uint8_t)fault;
    w16_ram(BEACON_STATUS_ADDR + offsetof(struct beacon_status, flags), flags);
    w16_ram(BEACON_STATUS_ADDR + offsetof(struct beacon_status, reserved), wait_reason);
    if (frames != 0xffffu) w16_ram(BEACON_STATUS_ADDR + offsetof(struct beacon_status, frames), frames);
    if (skipped != 0xffffu) w16_ram(BEACON_STATUS_ADDR + offsetof(struct beacon_status, skipped), skipped);
}
void eui_set_clock(uint32_t now_ms, uint32_t next_ms, uint32_t pending_since_ms, uint32_t last_tx_ms)
{
    w32_ram(BEACON_STATUS_ADDR + offsetof(struct beacon_status_timed, now_ms), now_ms);
    w32_ram(BEACON_STATUS_ADDR + offsetof(struct beacon_status, next_slot), next_ms);
    w32_ram(BEACON_STATUS_ADDR + offsetof(struct beacon_status_timed, pending_since_ms), pending_since_ms);
    w32_ram(BEACON_STATUS_ADDR + offsetof(struct beacon_status_timed, last_tx_ms), last_tx_ms);
}
void eui_set_gps(unsigned valid, const char *position19)
{
    if (valid) {
        aprs_ui_test_ram[0x13909] = 1;
        aprs_ui_test_ram[0x14d00] = 0x20;
        memcpy(aprs_ui_test_ram + 0x14d0f, position19, 19);
    } else {
        aprs_ui_test_ram[0x13909] = 0;
        aprs_ui_test_ram[0x14d00] = 0;
        memset(aprs_ui_test_ram + 0x14d0f, 0, 19);
    }
}
void eui_set_stock_units(unsigned miles)
{
    aprs_ui_test_ram[0x138fb] = miles ? 1 : 0;
}
void eui_set_channel(unsigned band, uint32_t hz)
{
    w32_ram(channel_work(band), hz);
    w32_ram(channel_work(band) + 4, 0);
    test_stock_confirm_band(aprs_ui_test_ram, band, hz);
}
void eui_set_stock_setting(unsigned address, unsigned value)
{
    if (address < 0x20000u) aprs_ui_test_ram[address] = (uint8_t)value;
}
void eui_set_settings_interval(unsigned seconds)
{
    aprs_settings_state()->active.interval_s = (uint16_t)seconds;
    aprs_settings_state()->draft.interval_s = (uint16_t)seconds;
}
unsigned eui_settings_interval(unsigned draft)
{
    return draft ? aprs_settings_state()->draft.interval_s : aprs_settings_state()->active.interval_s;
}

void eui_heard_clear(void)
{
    HEARD->count = 0;
    HEARD->read_index = 0;
    memset(&HEARD->detail, 0, sizeof HEARD->detail);
    memset(HEARD->entries, 0, sizeof HEARD->entries);
}
void eui_heard_set(unsigned index, const char *call, uint32_t time_ms, int has_position,
                   int32_t latitude, int32_t longitude, unsigned packets, unsigned motion,
                   int repeated, const char *packet)
{
    struct aprs_heard_entry *e;
    if (index >= APRS_HEARD_CAPACITY) return;
    e = &HEARD->entries[index];
    memset(e, 0, sizeof *e);
    e->time_ms = time_ms;
    strncpy(e->call, call, sizeof e->call - 1);
    if (packet) strncpy(e->packet, packet, sizeof e->packet - 1);
    e->packets = packets & 0x7fffu;
    e->position_at = (time_ms >> 16) & 127u;
    e->motion = (uint8_t)motion;
    e->repeated = repeated != 0;
    e->has_position = has_position != 0;
    e->position.latitude = latitude;
    e->position.longitude = longitude;
    e->length = packets ? 60 : 0;
    if (index + 1 > HEARD->count) HEARD->count = index + 1;
    EDITOR->heard_count = (uint8_t)HEARD->count;
}
/* A received AX.25 frame through the real Last Heard parser. */
int eui_heard_frame(const uint8_t *frame, unsigned length, uint32_t now)
{
    int added = aprs_heard_add(HEARD, frame, length, now);
    if (added) (void)aprs_heard_object(HEARD, frame, length, now);
    EDITOR->heard_count = (uint8_t)HEARD->count;
    return added;
}
void eui_heard_detail(unsigned index)
{
    if (index < HEARD->count) HEARD->detail = HEARD->entries[index];
}

void eui_modchip_clear(void)
{
    memset(aprs_ui_test_ram + LINK_COMP_ADDR, 0, sizeof(struct link_companion));
    memset(aprs_ui_test_ram + LINK_MSG_STATE_ADDR, 0, sizeof(struct link_msg_state));
    aprs_ui_test_ram[0x1c00cu] = 0;
    aprs_ui_test_ram[0x1c00d] = 0;
    aprs_ui_test_ram[0x1c00e] = 0;
    aprs_ui_test_ram[0x1c00f] = 0;
}
void eui_modchip_peer(unsigned link, unsigned heard, unsigned info, unsigned ip0, unsigned ip1,
                      unsigned ip2, unsigned ip3, const char *build, unsigned heard_s,
                      unsigned grant_s, unsigned tnc, unsigned now_ms)
{
    /* 0x1c00c is the platform module pointer (big-endian u32). */
    aprs_ui_test_ram[0x1c00c] = 0;
    aprs_ui_test_ram[0x1c00d] = 0;
    aprs_ui_test_ram[0x1c00e] = 0;
    aprs_ui_test_ram[0x1c00f] = 1;
    w32_ram(LINK_COMP_ADDR, LINK_COMP_MAGIC);
    w32_ram(LINK_COMP_ADDR + offsetof(struct link_companion, passes), 1234u);
    aprs_ui_test_ram[LINK_COMP_ADDR + offsetof(struct link_companion, link)] = (uint8_t)link;
    w32_ram(LINK_COMP_ADDR + offsetof(struct link_companion, peer_age),
            heard ? heard_s * LINK_COMP_PASSES_PER_S : LINK_COMP_NEVER);
    aprs_ui_test_ram[LINK_COMP_ADDR + offsetof(struct link_companion, info)] = (uint8_t)(info ? 1 : 0);
    aprs_ui_test_ram[LINK_COMP_ADDR + offsetof(struct link_companion, ip)] = (uint8_t)ip0;
    aprs_ui_test_ram[LINK_COMP_ADDR + offsetof(struct link_companion, ip) + 1] = (uint8_t)ip1;
    aprs_ui_test_ram[LINK_COMP_ADDR + offsetof(struct link_companion, ip) + 2] = (uint8_t)ip2;
    aprs_ui_test_ram[LINK_COMP_ADDR + offsetof(struct link_companion, ip) + 3] = (uint8_t)ip3;
    memset(aprs_ui_test_ram + LINK_COMP_ADDR + offsetof(struct link_companion, xver), 0, 8);
    if (build) memcpy(aprs_ui_test_ram + LINK_COMP_ADDR + offsetof(struct link_companion, xver), build,
                      strlen(build) > 8 ? 8 : strlen(build));
    w32_ram(LINK_COMP_ADDR + offsetof(struct link_companion, grant_left),
            grant_s * LINK_COMP_PASSES_PER_S);
    w32_ram(LINK_MSG_STATE_ADDR, LINK_MSG_STATE_MAGIC);
    aprs_ui_test_ram[LINK_MSG_STATE_ADDR + offsetof(struct link_msg_state, authorized)] = tnc != 0;
    (void)now_ms;
}
void eui_modchip_pass(unsigned passes)
{
    w32_ram(LINK_COMP_ADDR + offsetof(struct link_companion, passes), passes);
}
uint32_t eui_modchip_request_value(void)
{
    return r32_ram(LINK_COMP_ADDR + offsetof(struct link_companion, request));
}
unsigned eui_modchip_watch(void)
{
    return aprs_ui_test_ram[LINK_COMP_ADDR + offsetof(struct link_companion, watch)];
}

void eui_native_press(unsigned band)
{
    aprs_ui_test_ram[0x1397b] = (uint8_t)(0x8b | ((band & 1u) << 6));
    aprs_ui_test_ram[0xce9] = (uint8_t)(3u + (band & 1u));
    mapped = 0;
    key_event(3u + (band & 1u), 0x17);
    (void)aprs_ui_action(0x21);
    aprs_ui_tick();
    (void)aprs_ui_action(0x22);
    eui_release();
}

void eui_dial_native(unsigned band, int delta)
{
    if (band < 2) dial_steps[band] += delta;
}
void eui_dial_editor(unsigned band, int delta)
{
    unsigned address = 0x12049u + (band ? 1u : 0u);
    aprs_ui_test_ram[address] = (uint8_t)(aprs_ui_test_ram[address] + delta);
}

void eui_page(void)
{
    uint8_t *page = aprs_ui_test_ram + 0xd1c;
    unsigned screen = rd16(0x13983u);
    unsigned i;
    page[0] = 9;
    page[1] = screen == MODCHIP_SCREEN ? (uint8_t)(MODCHIP_SCREEN - 1u) : 85u;
    page[2] = 0;
    page[3] = 1;
    page[4] = 1;
    page[5] = 0;
    page[6] = 0;
    page[7] = 0;
    page[8] = 0;
    for (i = 9; i < 191; ++i) page[i] = ' ';
    aprs_ui_page(page);
}

void eui_menu_page(void)
{
    (void)aprs_menu_page(1, 0, 0, 0);
    aprs_ui_test_ram[0xc94 + 5] = 2;
    aprs_ui_test_ram[0xc94 + 0x440] = 1;
}

void eui_block(uint8_t *out)
{
    memcpy(out, aprs_ui_test_ram + 0xc94, 0x444);
    out[5] = 2;
    out[0x440] = 1;
}

/* Stock pop model for setting screens opened from MENU: the stock key
 * handler moves the screen stack on an unconsumed BACK/MENU action. */
void eui_stock_pop(void) { test_stock_pop(&stock_model, aprs_ui_test_ram); }

void eui_set_tx_band(unsigned band)
{
    struct aprs_settings *s = aprs_settings_state();
    s->active.band = (uint8_t)((s->active.band & ~APRS_PREF_TX_B) |
                               ((band & 1u) ? APRS_PREF_TX_B : 0u));
    s->draft.band = (uint8_t)((s->draft.band & ~APRS_PREF_TX_B) |
                              ((band & 1u) ? APRS_PREF_TX_B : 0u));
}

/* Small accessors for assertions that are not pixels (state checks paired
 * with the rendered screen assertions in the Python suite). */
unsigned eui_state_owned(void) { return STATE->owned; }
unsigned eui_state_pending_open(void) { return STATE->pending_open; }
unsigned eui_editor_page(void) { return EDITOR->page; }
unsigned eui_editor_selected(void) { return EDITOR->selected; }
unsigned eui_owner(void) { return aprs_owner; }
unsigned eui_channel(void) { return aprs_channel; }
unsigned eui_dial_owner(void) { return aprs_dial_owner; }
void eui_set_draft_interval(unsigned seconds)
{
    aprs_settings_state()->draft.interval_s = (uint16_t)seconds;
}
void eui_set_active_interval(unsigned seconds)
{
    aprs_settings_state()->active.interval_s = (uint16_t)seconds;
}
