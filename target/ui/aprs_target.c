/* MAIN-only UI binding. Stock remains the driver for keys and navigation. */
#include "aprs_target.h"
#include "../aprs_channel.h"
#include "../ais.h"
#include "../platform/module_ui.h"
#include "../service/runner.h"
#include "../settings/runtime.h"
#include "aprs_editor.h"
#include "home_key.h"
#include "aprs_head_title.h"
#include "panel_layout.h"
#include "../aprs_gps.h"
#include "../build_id.h"
#include "../aprs_motion.h"
#include "../modules/aprsrx/afsk.h"
#include "aprs_view.h"
#include "aprs_adl_build.h"
#include <stddef.h>
#ifdef COMPANION
#include "modchip.h"
#include "menu_slots.h"
#include "../link_companion.h"
#include "../link_msg.h"
#endif
uint8_t aprs_channel, aprs_owner, aprs_dial_owner;
void aprs_dashboard_input(struct aprs_view_input *);
#ifdef APRS_UI_HOST_TEST
extern uint8_t aprs_ui_test_ram[0x20000];
extern uint32_t aprs_ui_test_map(uint32_t);
extern void aprs_ui_test_push(uint16_t, uint16_t);
extern const struct ram_ui_module *aprs_ui_test_module(void);
extern uint32_t aprs_ui_test_module_input(uint32_t, int32_t);
extern void aprs_ui_test_module_page(uint8_t *, struct overlay *);
#define HEARD ((struct aprs_heard *)(void *)(aprs_ui_test_ram + APRS_HEARD_ADDR))
#define STATE ((struct aprs_ui_state *)(void *)(aprs_ui_test_ram + APRS_UI_ADDR))
#define EDITOR ((struct aprs_editor *)(void *)(aprs_ui_test_ram + APRS_EDITOR_ADDR))
static uint8_t rd8(uint32_t a) { return aprs_ui_test_ram[a]; }
static void wr8(uint32_t a, uint8_t b) { aprs_ui_test_ram[a] = b; }
#define STOCK_MAP aprs_ui_test_map
#define STOCK_PUSH aprs_ui_test_push
#define STOCK_MENU_PAGE aprs_ui_test_menu_page
extern uint32_t aprs_ui_test_menu_page(uint32_t, uint32_t, uint32_t, uint32_t);
#else
#define HEARD ((struct aprs_heard *)APRS_HEARD_ADDR)
#define STATE ((struct aprs_ui_state *)APRS_UI_ADDR)
#define EDITOR ((struct aprs_editor *)APRS_EDITOR_ADDR)
static uint8_t rd8(uint32_t a) __attribute__((noipa));
static uint8_t rd8(uint32_t a) { return *(volatile uint8_t *)a; }
static void wr8(uint32_t a, uint8_t b) __attribute__((noipa));
static void wr8(uint32_t a, uint8_t b) { *(volatile uint8_t *)a = b; }
#define STOCK_MAP ((uint32_t (*)(uint32_t))0xfff3a371u)
#define STOCK_PUSH ((void (*)(uint16_t, uint16_t))0xfff5423eu)
#define STOCK_MENU_PAGE ((uint32_t (*)(uint32_t, uint32_t, uint32_t, uint32_t))0xfff2e062u)
#endif
static uint16_t rd16(uint32_t a) { return (uint16_t)((unsigned)rd8(a) << 8 | rd8(a+1)); }
static uint32_t rd32(uint32_t a) { return (uint32_t)rd16(a) << 16 | rd16(a+2); }
static int our_page(void) { return rd16(0x13983u) == 0x56u; }
/* Distances follow the radio's Menu > Units > Altitude/Distance (stock
 * setting 173, byte 138FB: 0 m/km, 1 ft/mi). Read only. */
static unsigned stock_km(void) { return rd8(0x138fbu) == 0u; }
/* Stock screen stack: entries {screen u16, state u16} from 13987, depth at
 * 139D7; the current screen is 13983. The screen under the current one. */
static unsigned screen_below(void)
{
    unsigned depth = rd8(0x139d7u);
    return depth ? rd16(0x13987u + 4u * (depth - 1u)) : 0xffffu;
}
/* Our MENU item is {1, 0x56} in the top list (build_integrated.py). Opening
 * the Version screen straight from the top MENU (screen 1) means it. */
#define MENU_ITEM_SCREEN 0x56u
#define MENU_FROM_TOP(s) ((s)->reserved[0])
/* The head's startup identity at 12038 is six ASCII digits: major '1', a
 * two-digit minor, then the 000 regional suffix ("127000" = 1.27-000,
 * "130000" = 1.30-000). */
static int head_at_least(unsigned minor_min)
{
    unsigned tens = rd8(0x12039u), ones = rd8(0x1203au);
    if (rd8(0x12038u) != '1' || tens < '0' || tens > '9' || ones < '0' || ones > '9' ||
        rd8(0x1203bu) != '0' || rd16(0x1203cu) != 0x3030u) return 0;
    return (tens - '0') * 10u + (ones - '0') >= minor_min;
}
/* Head 1.26+ executes the APRS draw list. Older heads would leave the side
 * invisible while MAIN still claimed taps on that half, so both wait for it. */
/* Head 1.27+ carries the APRS label in menu label row 1. */
static int head_has_menu_label(void) { return head_at_least(27u); }
static int head_has_adl(void) { return head_at_least(26u); }

static const uint8_t aprs_panel_kinds[] = {
    [EDITOR_STATUS] = PANEL_LIST, [EDITOR_ACTIONS] = PANEL_LIST,
    [EDITOR_SETTINGS] = PANEL_LIST, [EDITOR_VALUE] = PANEL_EDITOR,
    [EDITOR_HEARD] = PANEL_LIST, [EDITOR_HEARD_DETAIL] = PANEL_DETAIL,
    [EDITOR_DETAILS] = PANEL_DETAIL, [EDITOR_RADAR] = PANEL_DETAIL, [EDITOR_CHANNEL] = PANEL_DETAIL,
    [EDITOR_ACTIVITY] = PANEL_DETAIL,
    [EDITOR_WX] = PANEL_DETAIL, [EDITOR_NETWORK] = PANEL_DETAIL,
    [EDITOR_NEARBY] = PANEL_DETAIL, [EDITOR_MESSAGES] = PANEL_DETAIL
};
static const uint8_t aprs_panel_actions[sizeof aprs_panel_kinds] = {
    [EDITOR_STATUS] = PANEL_NO_ACTION, [EDITOR_ACTIONS] = PANEL_SELECT,
    [EDITOR_SETTINGS] = PANEL_SELECT, [EDITOR_VALUE] = PANEL_APPLY,
    [EDITOR_HEARD] = PANEL_SELECT, [EDITOR_HEARD_DETAIL] = PANEL_NO_ACTION,
    [EDITOR_DETAILS] = PANEL_NO_ACTION, [EDITOR_RADAR] = PANEL_NO_ACTION, [EDITOR_CHANNEL] = PANEL_SELECT
};

/* Startup identity supplied by the head over the controller link: "125000"
 * is 1.25-000, the first head with the confirmation key. */
static int head_has_confirm(void) { return head_at_least(25u); }

static unsigned displayed_panel_action(void)
{
    uint8_t header[8];
    for (unsigned i = 0; i < sizeof header; ++i) header[i] = rd8(0xd1cu + i);
    return ui_panel_action(header);
}
/* Home APRS side (notes/APRS-UI.md#aprs-side). Private, rebuilt each boot. */
#define ADL_RAM (0xc94u + ADL_OFFSET)
#ifdef APRS_UI_HOST_TEST
#define ADL_RECORD (aprs_ui_test_ram + ADL_RAM)
#else
#define ADL_RECORD ((uint8_t *)ADL_RAM)
#endif
/* Main list view state, in the settings reservation's tail. `call` names the
 * highlighted row as drawn, valid while the selection is still `at`. */
#define APRS_LIST_ADDR 0x1c930u
struct aprs_list { char call[10]; uint8_t object, at, nearest; };
_Static_assert(APRS_SETTINGS_ADDR+sizeof(struct aprs_settings)<=APRS_LIST_ADDR &&
               APRS_LIST_ADDR+sizeof(struct aprs_list)<=0x1c940u,"list state overlap");
_Static_assert(APRS_HEARD_ADDR+sizeof(struct aprs_heard)<=APRS_MOTION_ADDR,"motion overlap");
#ifdef APRS_UI_HOST_TEST
#define LIST ((struct aprs_list *)(void *)(aprs_ui_test_ram+APRS_LIST_ADDR))
#else
#define LIST ((struct aprs_list *)APRS_LIST_ADDR)
#endif
#define SIDE_EVENT_MS 2500u
#define SIDE_MESSAGE_MS 8000u
/* Stock changes the screen id and the block class at different times (the
 * block rebuild runs about twice a second), so pressing MENU or returning home
 * passes through a short gap where the head still paints home but MAIN's
 * side_home() is false. Keep the home list through a gap this short. */
#define SIDE_GAP_MS 1000u
static struct {
    uint8_t shown, side, event, warn, in_gap;
    uint16_t crc;
    uint32_t event_until, composed, heard_at, gap_since;
    char heard_by[APRS_VIEW_CALL];
} side_state;
static int side_home(void);
static int main_side_touch(unsigned code);
static unsigned monitor_model(struct aprs_view_input *, struct aprs_view_station *, const uint8_t *, unsigned, unsigned, struct aprs_view *);
#include "radio_data.h"
#include "message_data.h"
#include "channel_tune.h"

/* Uses the tail of the UI slot. The first eight bytes are also read by
 * combined.py. A stock page push and a radio mode have separate lifetimes. */
struct channel_session {
    uint8_t rev, active, band, wanted, pending, restoring, confirmed, profile_flags;
    struct channel_origin origin;
    uint32_t requested, since, prompt_until;
    uint8_t move, legacy, prompt, failed;
};
_Static_assert(sizeof(struct aprs_ui_state) <= 0x28 && sizeof(struct channel_session) <= 0x28,
               "native APRS state overflows UI slot");
#ifdef APRS_UI_HOST_TEST
#define tune (*(struct channel_session *)(void *)(aprs_ui_test_ram+0x1c3c8u))
#else
#define tune (*(struct channel_session *)0x1c3c8u)
#endif
static unsigned focus(void) { return (rd8(0x1397bu) >> 6) & 1u; }
static void channel_reset(void)
{
    aprs_owner = aprs_dial_owner = APRS_NONE;
    aprs_dial_discard();
    wipe(&tune,sizeof tune);
    tune.rev=1;
    tune.confirmed=APRS_NONE;
    side_state.shown=0;
}

static void keep_reset(void);
#ifdef COMPANION
static void modchip_reset(void);
#endif
static void init(void)
{
    if (STATE->magic != APRS_UI_MAGIC) {
        uint8_t *q = (uint8_t *)&side_state;
        unsigned j;
        for (j = 0; j < sizeof side_state; ++j) q[j] = 0;
        uint8_t *p = (uint8_t *)STATE;
        unsigned i;
        for (i = 0; i < sizeof *STATE; ++i) p[i] = 0;
        HEARD->count = 0;
        HEARD->read_index = 0;
        wipe(DRIVE,sizeof *DRIVE);
        wipe(LIST,sizeof *LIST);
        wipe(MOTION,sizeof *MOTION);
        MOTION->tx_course=APRS_NO_COURSE;
        wipe(WATCH,sizeof *WATCH);
        wipe(&traffic,sizeof traffic);
        channel_reset();
        keep_reset();
#ifdef COMPANION
        modchip_reset();
#endif
        STATE->magic = APRS_UI_MAGIC;
        aprs_editor_init(EDITOR);
    }
}
static int service_ready(void)
{
    return rd32(0x1c3f0u) == 0x53564331u &&
        rd32(BEACON_STATUS_ADDR) == BEACON_STATUS_MAGIC &&
        rd16(BEACON_STATUS_ADDR + offsetof(struct beacon_status, rev)) == BEACON_STATUS_TIMED_REV;
}
#ifdef APRS_F_SWAP
/* A save can finish while a stock key is held. Only publish at reset. */
static uint8_t boot_key;
#include "f_layout.h"
#define F_ROWS 0x1c7e0u
typedef char rows_fit[0x1c680u + sizeof(struct aprs_packet) <= F_ROWS &&
                      F_ROWS + F_LAYOUT_SLOTS <= APRS_SETTINGS_ADDR ? 1 : -1];
#ifdef APRS_F_LAYOUT
#include "f_codec.h"
#ifdef APRS_UI_HOST_TEST
#define BOOT_LAYOUT (aprs_ui_test_ram + 0x1c7d0u)
#else
#define BOOT_LAYOUT ((uint8_t *)0x1c7d0u)
#endif
_Static_assert(0x1c680u + sizeof(struct aprs_packet) <= 0x1c7d0u, "layout overlaps scratch");
static int layout_saved(const uint8_t packed[8])
{
    uint8_t saved[8];
    aprs_layout_get(saved);
    for (unsigned i = 0; i < sizeof saved; ++i) if (saved[i] != packed[i]) return 0;
    return 1;
}
#endif
void aprs_home_boot(void)
{
    boot_key = (uint8_t)aprs_settings_home_key();
#ifdef APRS_UI_HOST_TEST
    static const uint8_t source[15] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    uint8_t *rows = aprs_ui_test_ram + F_ROWS;
#else
    const uint8_t *source = (const uint8_t *)0xfffbe862u;
    uint8_t *rows = (uint8_t *)F_ROWS;
#endif
#ifdef APRS_F_LAYOUT
    uint8_t order[F_LAYOUT_SLOTS];
    aprs_layout_get(BOOT_LAYOUT);
    if (f_unpack(order, BOOT_LAYOUT)) {
        for (unsigned i = 0; i < F_LAYOUT_SLOTS; ++i) rows[i] = source[order[i]];
        boot_key = (uint8_t)((f_layout_dest(order,14) + 1u) % 15u);
        return;
    }
#endif
    for (unsigned i = 0; i < F_LAYOUT_SLOTS; i += 5)
        f_layout_row(rows + i, source, i, boot_key);
}
#endif
static unsigned current_home_key(void)
{
#ifdef APRS_F_SWAP
    return boot_key;
#elif defined(APRS_HOME_KEY_TRIAL)
    return aprs_settings_home_key();
#else
    return 0;
#endif
}

/* Recheck the page and mode-filtered assignment after the stock mapper,
 * and again before acting on a deferred touch. See link0 softkey_allowed. */
static int home_entry(unsigned key)
{
    unsigned i, screen = rd8(0xce9u);
    if (!home_key_code(key) || screen < 1 || screen > 4 || rd16(0x13983u) ||
        rd8(0xacfcu) || rd8(0x139d7u)) return 0;
    unsigned page = rd8(0xe2au) - '0';
    if (page < 1 || page > 3) return 0;
    unsigned first = (page-1)*5+1;
    for (i = 0; i < 5; ++i) if (rd8(0xe28u+i) != home_key_header(first,i)) return 0;
#ifdef APRS_HOME_KEY_TRIAL
    /* Observe the displayed row only. The editor uses this last-seen snapshot
     * for guidance. A press always obtains fresh mode-filtered assignments. */
#ifdef APRS_UI_HOST_TEST
    extern uint8_t aprs_test_home_keys[5];
    const uint8_t *keys = aprs_test_home_keys;
#else
    uint8_t keys[8] __attribute__((aligned(4))) = {255,255,255,255,255};
    ((void (*)(uint8_t *))0xfff39b15u)(keys);
#endif
    for (unsigned col = 0; col < 5; ++col) {
        unsigned slot = (first+col)%15;
        uint16_t bit = (uint16_t)(1u << slot);
        EDITOR->home_seen |= bit;
        EDITOR->home_blank &= (uint16_t)~bit;
        if (!keys[col]) {
            uint8_t label[5];
            for (i = 0; i < 5; ++i) label[i] = rd8(home_key_addr(slot)+i);
            if (home_key_label_ok(label)) EDITOR->home_blank |= bit;
        }
    }
    if (!(EDITOR->home_blank & (1u << key))) return 0;
#endif
    return page == home_key_page(key);
}
static void reset_editor(void)
{
    uint16_t seen = EDITOR->home_seen, blank = EDITOR->home_blank;
    aprs_editor_init(EDITOR);
    EDITOR->home_seen = seen;
    EDITOR->home_blank = blank;
}
static int pending_home_entry(void)
{
    unsigned key = current_home_key();
    return STATE->pending_key == key && home_entry(key);
}
static void reset_draft(void)
{
    aprs_settings_state()->draft = aprs_settings_state()->active;
    EDITOR->home_key = (uint8_t)aprs_settings_home_key();
#ifdef APRS_F_LAYOUT
    aprs_layout_get(EDITOR->layout);
#endif
}
static int details_visible(void)
{
    /* Every APRS page carries the binding marker in row 1 (never drawn by
     * the panel). Commands act only while that page is what MAIN published. */
    static const char marker[]="APRS MENU / BACK: STATUS";
    unsigned i;
    if (!STATE->owned || STATE->suspended) return 0;
    if (rd16(0x13983u) != 0x56u || rd8(0xce9u) != 0x1du) return 0;
    for(i=0;i<sizeof marker-1;++i)
        if(rd8(0xd1cu+PAGE_HDR+PAGE_COLS+i)!=(uint8_t)marker[i]) return 0;
    return 1;
}
static void leave(const struct aprs_control_context *ctx)
{
    STATE->owned = 0; STATE->suspended = 0; STATE->open_depth = 0;
    STATE->displayed_command = 0;
    MENU_FROM_TOP(STATE) = 0;
    STATE->module_press_claimed = 0;
    reset_editor();
    (void)aprs_controls_step(&STATE->controls, UI_LEAVE, ctx);
}
/* MENU > APRS: stock pushed the Version screen from the top MENU. Adopt it
 * on Settings. Opened any other way (Others > Information) it stays About.
 * Runs from the page build as well as the tick, so the first frame is
 * already Settings. Adopting never arms. */
static void menu_adopt(void)
{
    struct aprs_control_context open = {1, 0, 0};
    /* Reopening the menu during a save must not replace its draft or
     * adopt the previous layout while verification is in progress. */
    if (aprs_settings_busy()) return;
    if (STATE->magic != APRS_UI_MAGIC || STATE->owned || STATE->pending_open || !our_page() ||
        rd8(0xce9u) != 0x1du || screen_below() != 1u || !head_has_menu_label() || !service_ready())
        return;
    (void)aprs_controls_step(&STATE->controls, UI_OPEN, &open);
    STATE->owned = 1;
    STATE->suspended = 0;
    STATE->open_depth = rd8(0x139d7u);
    ++STATE->opens;
    MENU_FROM_TOP(STATE) = 1;
    reset_editor();
    reset_draft();
    EDITOR->page = EDITOR_SETTINGS;
    EDITOR->selected = 0;
}
static unsigned quiescent(void)
{
    return !rd32(BEACON_STATUS_ADDR+offsetof(struct beacon_status,armed)) &&
        rd8(BEACON_STATUS_ADDR+offsetof(struct beacon_status,phase))==BEACON_PHASE_IDLE &&
        !rd8(BEACON_STATUS_ADDR+offsetof(struct beacon_status,fault)) && !rd8(0x1b707u) &&
        !(rd16(BEACON_STATUS_ADDR+offsetof(struct beacon_status,flags))&(BEACON_MANUAL|BEACON_MESSAGE)) &&
        !(rd8(0x12422u)&0x80u) && !rd8(0x11fddu);
}
static void channel_commit(unsigned channel, uint32_t now)
{
    if (channel == aprs_channel) return;
    aprs_channel = (uint8_t)channel;
    HEARD->count = EDITOR->heard_count = 0;
    HEARD->read_index = rd32(0x1b728u);
    wipe(&traffic,sizeof traffic);
    wipe(&DRIVE->rx,sizeof DRIVE->rx);
    traffic.minute=now;
    side_state.event_until=now;
    side_state.shown=0;
    EDITOR->radar_valid=0;
}

static int tune_idle(void)
{
    return service_ready() && quiescent() && !aprs_settings_busy() &&
        !rd8(0x1c3f8u) && !rd8(0x11d3bu) && !(rd8(0x675u)&128u) &&
        !(rd8(0x695u)&128u) &&
        !(rd16(BEACON_STATUS_ADDR+offsetof(struct beacon_status,flags))&BEACON_PENDING);
}

static void silence_channel(void)
{
    aprs_owner=tune.confirmed=APRS_NONE;
    side_state.shown=0;
}
static int channel_ready(void)
{
    return tune.active && aprs_owner==tune.band && !tune.pending && !tune.restoring &&
           channel_matches(tune.band,tune.requested,&tune.origin) &&
           channel_confirmed(tune.band,tune.requested);
}
static int tx_channel(void)
{
    return channel_ready() && aprs_tx_allowed(aprs_channel);
}
static int can_tune(void)
{
    return tune_idle() && !rd8(0x1b705u); /* coordinator has stopped the decoder */
}
static void begin_channel(unsigned b, unsigned legacy, uint32_t now)
{
    uint32_t hz=rd32(channel_work(b));
    if (!can_tune() || !hz || !fm_ready(b) || !channel_confirmed(b,hz)) {
        tune.band=b;
        aprs_editor_notice(EDITOR,"Need idle FM VFO or MR");
        tune.failed=1;
        tune.prompt_until=now+3000u;
        return;
    }
    channel_reset();
#ifdef DMR_CAPTURE
    if (b && aprs_dmr(aprs_channel)) {
        aprs_editor_notice(EDITOR,"DMR needs side A");
        return;
    }
#endif
    channel_snapshot(b,&tune.origin);
    tune.band=b;
    tune.legacy=legacy;
    tune.active=1;
    /* APRS has its own channel memory, even when the old MR happens
     * to be on one of the APRS frequencies. */
    tune.wanted=aprs_channel;
    EDITOR->notice[0]=0;
    tune.requested=aprs_frequency(tune.wanted);
    tune.since=now;
    tune.pending=1;
    if (!legacy) aprs_dial_owner=b;
    request_fm(b,tune.requested);
}
static void exit_channel(unsigned move)
{
    silence_channel();
    aprs_dial_owner=APRS_NONE;
    tune.move=move;
    tune.prompt=0;
    tune.restoring=1;
}
static void toggle_channel(unsigned band, uint32_t now)
{
    if (!tune.active) begin_channel(band,0,now);
    else if (!tune.restoring) {
        if (band==tune.band) exit_channel(0);
        else if (tune.prompt && (int32_t)(tune.prompt_until-now)>0) exit_channel(band+1);
        else {
            tune.prompt=1;
            tune.prompt_until=now+4000u;
            side_state.shown=0;
        }
    }
}
static void select_channel(unsigned channel, uint32_t now)
{
    if (channel>=APRS_CHANNELS || !tune.active || tune.restoring) {
        aprs_editor_notice(EDITOR,"Press APRS on Home");
        return;
    }
#ifdef DMR_CAPTURE
    if (tune.band && aprs_dmr(channel)) {
        aprs_editor_notice(EDITOR,"DMR needs side A");
        return;
    }
#endif
    if (channel==tune.wanted) return;
    tune.wanted=channel;
    tune.prompt=0;
    silence_channel();
    if (!tune.pending) tune.since=now;
}
static void dial_channel(int delta, uint32_t now)
{
    int count=APRS_CHANNELS;
#ifdef DMR_CAPTURE
    if (tune.band) count--;
#endif
    select_channel(((tune.wanted+delta)%count+count)%count,now);
}
static void channel_tick(uint32_t now)
{
    unsigned b=tune.band;
    int steps;
    if (!tune.active) return;
    if (tune.prompt && (int32_t)(tune.prompt_until-now)<=0) tune.prompt=0;
    if (tune.legacy && !STATE->owned && !tune.restoring) exit_channel(0);
    /* Back pops the screen before the Home display block is current.
     * CFC belongs to the painter. Keep using it for drawing and dial
     * claims, never as an exit request. The radio owns dual-watch state. */
    if (!tune.legacy && !tune.restoring && !(rd8(0x1397bu)&0x80u)) exit_channel(0);
    if (tune.restoring==2) {
        unsigned move=tune.move;
        if (!channel_origin_matches(b,&tune.origin) || now-tune.since>=1500u) {
            channel_reset();
            tune.band=b;
            tune.failed=2;
            tune.prompt_until=now+3000u;
            aprs_editor_notice(EDITOR,"Check FM restore");
        } else if (channel_confirmed(b,tune.origin.hz)) {
            channel_reset();
            if (move && side_home() && focus()==move-1) begin_channel(move-1,0,now);
        }
        return;
    }
    if (!channel_matches(b,tune.requested,&tune.origin)) {
        /* A stock memory, mode or frequency change wins. Never restore over it. */
        channel_reset();
        return;
    }
    steps=aprs_dial_take(b);
    if (steps && !tune.restoring) dial_channel(steps,now);
    if (!channel_confirmed(b,tune.requested)) {
        if (!tune.pending) {
            silence_channel();
            tune.pending=1;
            tune.since=now;
        }
        if (!tune.restoring && now-tune.since<1500u) return;
        if (!tune.restoring) {
            aprs_editor_notice(EDITOR,"APRS tune timeout");
            exit_channel(0);
        }
    }
    tune.pending=0;
    if (tune.restoring || tune.requested!=aprs_frequency(tune.wanted)) {
        silence_channel();
        if (!can_tune() || !fm_ready(b)) {
            if (now-tune.since>=1500u) tune.failed=1;
            return;
        }
        tune.failed=0;
        tune.since=now;
        tune.pending=1;
        if (tune.restoring) {
            tune.restoring=2;
            restore_fm(b,&tune.origin);
        } else {
            tune.requested=aprs_frequency(tune.wanted);
            request_fm(b,tune.requested);
        }
        return;
    }
    if (aprs_owner!=b) {
        channel_commit(tune.wanted,now);
        tune.profile_flags=aprs_fast(aprs_channel) | (aprs_tx_allowed(aprs_channel)<<1);
#ifdef DMR_CAPTURE
        if (aprs_dmr(aprs_channel)) tune.profile_flags=4;
#endif
        aprs_owner=tune.confirmed=b;
        side_state.shown=0;
    }
}

/* APRS mode survives power-off: side, channel and what the side was on before. Always comes back
 * disarmed. Saved two seconds after it settles, and never while AUTO is armed (nothing changes then).
 * A change gets one try. If that fails, the next one waits until some other save has worked. */
#define KEEP_SETTLE_MS 2000u
#define RESUME_WAIT_MS 30000u
#define KEEP_UNKNOWN 0x3fffu    /* a save has begun: what flash holds is not known yet */
static struct { uint32_t since; uint16_t now, seen:14, tried:1, booted:1; } keep;
_Static_assert(APRS_CHANNELS <= 32 && sizeof keep == 8, "resume word or private RAM");
static void keep_reset(void) { wipe(&keep,sizeof keep); }
static unsigned keep_bits(void)
{
    if (!tune.active || tune.legacy || tune.restoring) return 0;
    return APRS_RESUME_WORD(tune.band,tune.wanted);
}
static void keep_origin(uint8_t o[APRS_ORIGIN_BYTES])
{
    unsigned i;
    for (i=0;i<4u;++i) {
        o[i]=(uint8_t)(tune.origin.hz>>(24u-8u*i));
        o[4u+i]=(uint8_t)(tune.origin.offset>>(24u-8u*i));
    }
    o[8]=tune.origin.rx_flags; o[9]=tune.origin.duplex_flags; o[10]=tune.origin.tone_flags;
}
static void resume_channel(uint32_t now)
{
    uint8_t o[APRS_ORIGIN_BYTES];
    aprs_settings_origin(o);
    const unsigned bits=aprs_settings_resume(), b=(bits&APRS_PREF_RESUME_B)!=0, c=bits>>APRS_PREF_RESUME_CHANNEL;
    const uint32_t live=rd32(channel_work(b)), was=(uint32_t)o[0]<<24|(uint32_t)o[1]<<16|(uint32_t)o[2]<<8|o[3];
#ifdef DMR_CAPTURE
    if (aprs_dmr(c)) { keep.booted=1; return; }
#endif
    if (!(bits&APRS_PREF_RESUME) || c>=APRS_CHANNELS || tune.active || now>=RESUME_WAIT_MS) { keep.booted=1; return; }
    if (STATE->owned || !side_home() || !head_has_adl() || !can_tune() || !live || !fm_ready(b) || !channel_confirmed(b,live)) return;
    aprs_channel=(uint8_t)c;
    begin_channel(b,0,now);
    if (!tune.active) return;
    keep.booted=1;
    /* Stock may have kept the APRS frequency as the VFO's own. Then leaving APRS goes back to the one before it. */
    if (live==aprs_frequency(c) && was && !((o[8]^tune.origin.rx_flags)&0xf0u) &&
        !((o[9]^tune.origin.duplex_flags)&0xf3u) && !((o[10]^tune.origin.tone_flags)&0xf0u)) {
        tune.origin.hz=was;
        tune.origin.offset=(uint32_t)o[4]<<24|(uint32_t)o[5]<<16|(uint32_t)o[6]<<8|o[7];
        tune.origin.rx_flags=o[8]; tune.origin.duplex_flags=o[9]; tune.origin.tone_flags=o[10];
    }
}
static void keep_tick(uint32_t now)
{
    uint8_t origin[APRS_ORIGIN_BYTES];
    unsigned bits;
    if (!service_ready() || aprs_settings_state()->magic!=APRS_SETTINGS_MAGIC) return;
    if (!keep.booted) {
        resume_channel(now);
        keep.now=(uint16_t)keep_bits();
        keep.seen=keep.now&KEEP_UNKNOWN;
        keep.since=now;
        return;
    }
#ifdef DMR_CAPTURE
    /* A bench capture must not replace the saved APRS session. */
    if (tune.active && aprs_dmr(tune.wanted)) return;
#endif
    bits=keep_bits();
    if (bits!=keep.now) { keep.now=(uint16_t)bits; keep.since=now; keep.tried=0; }
    if (bits==keep.seen || now-keep.since<KEEP_SETTLE_MS || STATE->owned || (bits && !channel_ready())) return;
    if (aprs_settings_busy() || (keep.tried && aprs_settings_state()->status==SETTINGS_FAILED)) return;
    keep_origin(origin);
    if (!aprs_settings_remember(bits,origin,quiescent())) return;
    if (aprs_settings_busy()) { keep.seen=KEEP_UNKNOWN; keep.tried=1; }
    else keep.seen=bits&KEEP_UNKNOWN;                /* read back and committed, or nothing to change */
}

static void editor_action(unsigned action)
{
    struct aprs_settings *settings=aprs_settings_state();
    uint32_t now=rd32(BEACON_STATUS_ADDR+offsetof(struct beacon_status_timed,now_ms));
    uint32_t last=rd32(BEACON_STATUS_ADDR+offsetof(struct beacon_status_timed,last_tx_ms));
    if (action == EDITOR_ORIENTATION) { DRIVE->heading_up ^= 1; return; }
    if (action == EDITOR_ORDER) { LIST->nearest ^= 1; return; }
    if (action == EDITOR_SET_CHANNEL) {
        /* A busy or unconfirmed channel cannot queue a later switch. */
        if (!channel_ready() || !tune_idle()) return;
        select_channel(EDITOR->channel,now);
        return;
    }
    if ((action==EDITOR_SEND || action==EDITOR_ARM) &&
        !aprs_config_configured(&settings->active.packet)) {
        aprs_editor_notice(EDITOR,"Configure station first");
        return;
    }
    if (!tx_channel() && (action==EDITOR_SEND || action==EDITOR_ARM)) {
        aprs_editor_notice(EDITOR,"RX only: change channel");
        return;
    }
    if(action==EDITOR_SEND) {
        if(aprs_settings_busy()) aprs_editor_notice(EDITOR,"Saving: wait");
        else if(rd8(BEACON_STATUS_ADDR+offsetof(struct beacon_status,phase))!=BEACON_PHASE_IDLE)
            aprs_editor_notice(EDITOR,"TX busy / fault");
        else if(rd16(BEACON_STATUS_ADDR+offsetof(struct beacon_status,frames)) && (uint32_t)(now-last)<30000u)
            aprs_editor_notice(EDITOR,"Wait 30s after last TX");
        else {wr8(0x1c3f8u,'N');++STATE->commands;EDITOR->page=EDITOR_STATUS;EDITOR->sent_ms=now?now:1u;}
    } else if(action==EDITOR_ARM || action==EDITOR_DISARM) {
        if(aprs_settings_busy()) aprs_editor_notice(EDITOR,"Saving: wait");
        else {wr8(0x1c3f8u,action==EDITOR_ARM?'A':'D');++STATE->commands;EDITOR->page=EDITOR_STATUS;}
    } else if(action==EDITOR_REVERT) { reset_draft();
    } else if(action==EDITOR_APPLY || action==EDITOR_SAVE) {
        int ok;
        if(!quiescent()){aprs_editor_notice(EDITOR,"Disarm TX before applying");return;}
        if(!aprs_preferences_valid(&settings->draft)){aprs_editor_notice(EDITOR,"Invalid station settings");return;}
#ifdef APRS_F_SWAP
#ifdef APRS_F_LAYOUT
        if (action == EDITOR_APPLY && !layout_saved(EDITOR->layout)) {
#else
        if (action == EDITOR_APPLY && EDITOR->home_key != aprs_settings_home_key()) {
#endif
            aprs_editor_notice(EDITOR,"Pin needs save and restart");
            return;
        }
#endif
#ifdef APRS_F_LAYOUT
        ok=action==EDITOR_SAVE?aprs_layout_save(EDITOR->layout,1):
#else
        ok=action==EDITOR_SAVE?aprs_settings_save_with_home_key(EDITOR->home_key,1):
#endif
            aprs_settings_apply_with_home_key(EDITOR->home_key,1);
        aprs_editor_notice(EDITOR,ok?(action==EDITOR_SAVE?"Save requested":"Applied: RAM only"):"Settings busy / failed");
    }
}
#if defined(INTEGRATED_BUILD) || defined(APRS_UI_HOST_TEST)
static const char module_marker[] = MODULE_UI_MARKER;

static const struct ram_ui_module *owned_module(void)
{
    if (!STATE->owned || STATE->suspended || !our_page() ||
        rd8(0xce9u) != 0x1du || rd8(0x139d7u) != STATE->open_depth) return 0;
#ifdef APRS_UI_HOST_TEST
    return aprs_ui_test_module();
#else
    return active_ui_module();
#endif
}

static const struct ram_ui_module *visible_module(void)
{
    const struct ram_ui_module *module = owned_module();
    unsigned i;
    if (!module) return 0;
    for (i = 0; i < sizeof module_marker - 1u; ++i)
        if (rd8(0xd1cu + PAGE_HDR + PAGE_COLS + i) != (uint8_t)module_marker[i]) return 0;
    return module;
}

static int module_input(const struct ram_ui_module *module, unsigned event, int delta)
{
#ifdef APRS_UI_HOST_TEST
    uint32_t (*input)(uint32_t, int32_t) = aprs_ui_test_module_input;
    uint32_t passes = rd32(TICK_ADDR);
    (void)module;
#else
    uint32_t (*input)(uint32_t, int32_t) = (uint32_t (*)(uint32_t, int32_t))module->input;
    uint32_t passes = ((const volatile struct plat_tick *)TICK_ADDR)->passes;
#endif
    uint32_t result = input(event, delta);
    if (result == MODULE_UI_READ_STATUS) {
        input(MODULE_UI_STATUS, (int32_t)passes);
        return 1;
    }
    return result == MODULE_UI_CONSUMED;
}

static unsigned module_key(unsigned code)
{
    switch (code) {
    case 4: return MODULE_UI_SELECT;
    case 6: return MODULE_UI_PREVIOUS;
    case 7: return MODULE_UI_NEXT;
    case 8: return MODULE_UI_BACK;
    default: return 0;
    }
}
#endif

static void switch_group(void)
{
    DRIVE->group=(DRIVE->group+1u)%3u;
    for (unsigned i=0;i<5;++i) {
        struct watch_slot *s=&WATCH->slot[i];
        wipe(s,sizeof *s);
        s->hz=DRIVE->favorite[DRIVE->group][i];
        s->pinned=s->hz!=0;
    }
}

static void radio_key(unsigned touch)
{
    if (EDITOR->page==EDITOR_ACTIVITY) {
        struct watch_slot *s=&WATCH->slot[EDITOR->item%5];
        if (touch) { switch_group(); return; }
        if (s->hz) {
            s->pinned^=1;
            DRIVE->favorite[DRIVE->group][EDITOR->item%5]=s->pinned?s->hz:0;
        }
    } else if (EDITOR->page==EDITOR_WX) {
        DRIVE->graph=(DRIVE->graph+1u)%3u;
    } else if (EDITOR->page==EDITOR_NETWORK) {
        DRIVE->network^=1;
    } else if (EDITOR->page==EDITOR_NEARBY) {
        DRIVE->near_filter=(DRIVE->near_filter+1u)%5u;
        EDITOR->item=0;
    }
}

#ifdef COMPANION
/* MENU > Modchip (modchip.h, notes/LINK.md "Modchip menu"): its own stock
 * screen (36, a copy of Version's record) and the link module's companion
 * block. Only front-panel keys here ask for a grant, or choose Always, which
 * modchip_tick() then keeps renewing, also after power-off. */
static struct modchip_page modchip;          /* private RAM */
#define MODCHIP_SEARCH_MS 15000u
static struct { uint32_t passes, at, since; uint8_t pressed, shown, pop, always; uint16_t sample; uint8_t samples; } mc;   /* always: 0 not read yet, 1 off, 2 on */
static void modchip_reset(void) { wipe(&mc, sizeof mc); wipe(&modchip, sizeof modchip); }
/* Stock gives free screen 36 no BACK/MENU behavior: we pop it ourselves,
 * from the tick like the APRS push (FFF54081 pops one stack level). */
#ifdef APRS_UI_HOST_TEST
extern void aprs_ui_test_pop(void);
#define STOCK_POP aprs_ui_test_pop
#else
#define STOCK_POP ((void (*)(void))0xfff54081u)
#endif
static void side_dirty(void);
static uint32_t heard_now(void);
#define COMP_AT(f) (LINK_COMP_ADDR + (uint32_t)offsetof(struct link_companion, f))
#define MSG_AT(f) (LINK_MSG_STATE_ADDR + (uint32_t)offsetof(struct link_msg_state, f))
static void wr32(uint32_t a, uint32_t v)
{
    wr8(a, (uint8_t)(v >> 24)); wr8(a + 1u, (uint8_t)(v >> 16));
    wr8(a + 2u, (uint8_t)(v >> 8)); wr8(a + 3u, (uint8_t)v);
}
static int modchip_screen(void) { return rd16(0x13983u) == MODCHIP_SCREEN && rd8(0xce9u) == 0x1du; }
/* Trusted only while a module is loaded, the magic matches and it counts. */
static int comp_live(uint32_t now)
{
    uint32_t passes = rd32(COMP_AT(passes));
    if (!rd32(0x1c00cu) || rd32(LINK_COMP_ADDR) != LINK_COMP_MAGIC) return 0;
    if (passes != mc.passes) { mc.passes = passes; mc.at = now; return 1; }
    return now - mc.at < 2000u;
}
static void modchip_fill(struct modchip_view *v, uint32_t now)
{
    unsigned i;
    uint32_t age, left;
    for (i = 0; i < sizeof *v; ++i) ((uint8_t *)v)[i] = 0;
    v->tnc = rd32(LINK_MSG_STATE_ADDR) == LINK_MSG_STATE_MAGIC && rd8(MSG_AT(authorized));
    v->tx_ready = aprs_owner < 2u && aprs_tx_allowed(aprs_channel);
    v->always = mc.always == 2u;
    i = aprs_settings_remote_state();
    v->store = i == REMOTE_SAVING ? MODCHIP_STORING : i == REMOTE_WAITING ? MODCHIP_STORE_WAITS :
               i == REMOTE_FAILED ? MODCHIP_STORE_FAILED : MODCHIP_STORED;
    if (!comp_live(now)) { mc.samples = 0; return; }
    /* Older modules left the extension bytes untouched. Require two
     * different matching stamps before displaying counters from this RAM. */
    uint16_t stamp = rd16(COMP_AT(diagnostics_pass));
    if (rd8(COMP_AT(version)) != LINK_COMP_DIAGNOSTICS || stamp != (uint16_t)mc.passes) {
        mc.samples = 0;
    } else if (!mc.samples || mc.sample != stamp) {
        mc.sample = stamp;
        if (mc.samples < 2) ++mc.samples;
    }
    if (mc.samples == 2) {
        v->diagnostics = 1;
        v->accepted = rd32(COMP_AT(accepted));
        v->errors = rd32(COMP_AT(errors));
        v->invalid = rd32(COMP_AT(invalid));
    }
    v->phone = rd8(COMP_AT(phone)) == 1;
    i = rd8(COMP_AT(link));
    v->link = i == LINK_COMP_ACTIVE ? MODCHIP_ACTIVE : MODCHIP_QUIET;
    age = rd32(COMP_AT(peer_age));
    v->heard = age != LINK_COMP_NEVER;
    if (!mc.shown) mc.since = now;               /* a fresh visit starts the search */
    v->searching = now - mc.since < MODCHIP_SEARCH_MS;
    v->heard_s = age / LINK_COMP_PASSES_PER_S;
    left = rd32(COMP_AT(grant_left));
    v->grant_s = left ? (left + LINK_COMP_PASSES_PER_S - 1u) / LINK_COMP_PASSES_PER_S : 0u;
    v->info = rd8(COMP_AT(info)) == 1u;
    for (i = 0; i < 4u; ++i) v->ip[i] = rd8(COMP_AT(ip) + i);
    for (i = 0; i < 8u; ++i) {
        uint8_t c = rd8(COMP_AT(xver) + i);
        if (c < ' ' || c > '~') break;           /* the XIAO's text, filtered here */
        v->build[i] = (char)c;
    }
}
static void modchip_ui_page(uint8_t *buf)
{
    struct modchip_view v;
    unsigned previous;
    modchip_fill(&v, heard_now());
    if (v.link != MODCHIP_NO_MODULE) wr8(COMP_AT(watch), 1); /* keeps the link polling */
    modchip_render(&modchip, &v, buf);
    /* Stock builds screen 36 with Version's builder but names it 0x23 (screen
     * - 1) in header byte 1. Present it as Version (85): the head then paints
     * it with the Version painter, where our draw list and OK zone run. */
    if (buf[0] == 9u && buf[1] == (uint8_t)(MODCHIP_SCREEN - 1u) && !buf[2]) buf[1] = 85u;
    ui_panel_mark(buf, PANEL_LIST);
    if (!ui_panel_kind(buf) || !head_has_adl()) return;
    if (head_has_confirm()) buf[5] |= PANEL_SELECT;
    previous = rd8(ADL_RAM) == ADL_MAGIC0 ? (unsigned)(rd8(ADL_RAM + 6u) | rd8(ADL_RAM + 7u) << 8) : 0x10000u;
    (void)adl_panel(buf, ADL_RECORD);
    mc.shown = 1;
    if (rd8(ADL_RAM) == ADL_MAGIC0 && (unsigned)(rd8(ADL_RAM + 6u) | rd8(ADL_RAM + 7u) << 8) != previous)
        side_dirty();
}
static void modchip_act(unsigned code)
{
    struct modchip_view v;
    unsigned key = code == 6u ? MODCHIP_UP : code == 7u ? MODCHIP_DOWN : MODCHIP_OK;
    modchip_fill(&v, heard_now());
    switch (modchip_key(&modchip, &v, key)) {
    case MODCHIP_GRANT: wr32(COMP_AT(request), MODCHIP_GRANT_MIN * 60u * LINK_COMP_PASSES_PER_S); break;
    /* The choice holds at once; remote_tick() stores it. Noting it here too lets this pass show that. */
    case MODCHIP_ALWAYS: mc.always = 2; (void)aprs_settings_remote_set(1, 0); break;
    case MODCHIP_RETRY: aprs_settings_remote_retry(); /* fall through */
    case MODCHIP_REVOKE:
        mc.always = 1;
        if (v.link != MODCHIP_NO_MODULE) wr32(COMP_AT(request), LINK_COMP_REVOKE);
        (void)aprs_settings_remote_set(0, 0);
        break;
    case MODCHIP_TNC_ON: wr8(0x1c3f8u, 'M'); break;   /* beacon_run checks TX ownership */
    case MODCHIP_TNC_OFF: wr8(0x1c3f8u, 'm'); break;
    default: break;
    }
}
/* Always on: top the grant up while the module runs. The choice is stored when nothing is armed; a
 * save that fails is not repeated from here (settings/runtime.h). */
static void remote_tick(uint32_t now)
{
    if (!service_ready() || aprs_settings_state()->magic != APRS_SETTINGS_MAGIC) return;
    if (!mc.always) mc.always = (uint8_t)(1u + aprs_settings_remote());
    (void)aprs_settings_remote_set(mc.always == 2u, quiescent());
    if (mc.always == 2u && comp_live(now) && rd32(COMP_AT(grant_left)) < (MODCHIP_GRANT_MIN - 1u) * 60u * LINK_COMP_PASSES_PER_S)
        wr32(COMP_AT(request), MODCHIP_GRANT_MIN * 60u * LINK_COMP_PASSES_PER_S);
}
/* After the page: a panel record must not outlive it onto another class-1D screen. */
static void modchip_tick(void)
{
    if (!rd8(0x12046u) && !rd8(0x12047u) && !rd8(0x12048u)) mc.pressed = 0;
    if (mc.pop) {
        mc.pop = 0;
        if (modchip_screen() && rd8(0x139d7u) > 1u) STOCK_POP();
    }
    if (mc.shown && !modchip_screen()) {
        mc.shown = 0;
        mc.samples = 0;
        wipe(&modchip, sizeof modchip);
        if (rd16(0x13983u) != 0x56u && rd8(ADL_RAM) == ADL_MAGIC0 && rd8(ADL_RAM + 1u) == ADL_MAGIC1 &&
            rd8(ADL_RAM + 3u) == ADL_SCREEN_PANEL) {
            wr8(ADL_RAM, 0);
            side_dirty();
        }
    }
}
#endif

static unsigned selected_station(void);
#ifdef APRS_F_LAYOUT
/* The preview shares the channel picker byte. Its page is exclusive.
 * Distinguish the second pick even before the dial moves. */
static unsigned layout_preview(void)
{
    if (EDITOR->page == EDITOR_VALUE) {
        if (EDITOR->field == FIELD_LAYOUT)
            return (EDITOR->text[0] ? 0x80u : 0x40u) + EDITOR->cursor;
        if (EDITOR->field == FIELD_HOME_KEY) return 0x60u + EDITOR->cursor;
    }
    if (EDITOR->page == EDITOR_SETTINGS) return 0xc0u + EDITOR->selected;
    return 0;
}
#endif
uint32_t aprs_ui_action(uint32_t event)
{
    /* The stock mapper resolves the soft key through the current mode-filtered slot
     * table before we consider claiming a blank. All other actions pass on. */
    uint32_t action = STOCK_MAP(event);
    struct aprs_control_context ctx;
    struct aprs_control_result out;
    uint8_t cls = rd8(0x12002u), code = rd8(0x12003u), detail = rd8(0x12004u);
    unsigned live_match = rd8(0x12046u) == cls && rd8(0x12047u) == code && rd8(0x12048u) == detail;
    unsigned arrow;
    init();
#ifdef COMPANION
    /* Our screen: arrows move, OK (touch) or QUICK switches; BACK and MENU
     * return to the top MENU. */
    if (modchip_screen() && live_match && cls == 0x1du && !detail &&
        (code == 6u || code == 7u || code == 4u || code == PANEL_CONFIRM_KEY || code == 8u || code == 1u) &&
        (event == 0x21u || event == 0x22u)) {
        if (event == 0x21u && !mc.pressed) {
            mc.pressed = 1;
            if (code == 8u && modchip.details) modchip.details = 0;
            else if (code == 8u || code == 1u) mc.pop = 1;
            else modchip_act(code);
        }
        return 0;
    }
#endif
    arrow = (code == 6u || code == 7u) &&
        (EDITOR->page <= EDITOR_HEARD || EDITOR->page == EDITOR_CHANNEL || EDITOR->page >= EDITOR_RADAR);
    unsigned home_key = current_home_key();
    ctx.home_entry_allowed = (uint8_t)(live_match && !action && !detail &&
        (cls == 3 || (cls >= 1 && cls <= 4 && rd8(0xce9u) == cls)) &&
        code == home_key_code(home_key) && home_entry(home_key));
    ctx.details_visible = (uint8_t)details_visible();
    ctx.service_ready = (uint8_t)service_ready();
    /* A tap on the APRS side opens the APRS page instead of selecting the band.
     * While the side asks for band focus ("Select B to send") the tap stays
     * stock, so the same gesture selects the band. Top chips and soft keys
     * always stay stock. */
    if ((event == 0x21u || event == 0x22u) && side_state.shown && !side_state.warn && side_state.side==focus() && !STATE->owned &&
        live_match && cls >= 1 && cls <= 4 && cls == rd8(0xce9u) && !detail &&
        main_side_touch(code) && side_home() && !rd8(0xacfcu) && head_has_adl()) {
        if (event == 0x21u && !STATE->controls.pressed) {
            struct aprs_control_context open = ctx;
            open.home_entry_allowed = 1;
            out = aprs_controls_step(&STATE->controls, UI_OPEN, &open);
            if (out.navigation == UI_SHOW) STATE->pending_open = 2;
        }
        return 0;
    }
    if (event == 0x21u && ctx.home_entry_allowed) {
        if (side_home() && head_has_adl() && ctx.service_ready) {
            if (!STATE->controls.pressed && !STATE->pending_open) {
                STATE->controls.pressed=1;
                STATE->pending_key=(uint8_t)home_key;
                STATE->pending_open=3u+focus();
            }
            return action;
        }
        out = aprs_controls_step(&STATE->controls, UI_OPEN, &ctx);
        if (out.navigation == UI_SHOW) {
            STATE->pending_key = (uint8_t)home_key;
            STATE->pending_open = 1;
        }
        return action; /* stock's blank action is already zero */
    }
#if defined(INTEGRATED_BUILD) || defined(APRS_UI_HOST_TEST)
    {
        const struct ram_ui_module *module = owned_module();
        if (module) {
            unsigned key = module_key(code);
            if (code == PANEL_CONFIRM_KEY && head_has_confirm() && displayed_panel_action() == PANEL_SELECT)
                key = MODULE_UI_SELECT;
            if (live_match && cls == 0x1du && !detail && key) {
                if (event == 0x21u && !STATE->controls.pressed && visible_module()) {
                    STATE->controls.pressed = 1;
                    STATE->module_press_claimed = module_input(module, key, 1) ? (uint8_t)key : 0;
                }
                if ((event == 0x21u || event == 0x22u) && STATE->module_press_claimed == key)
                    return 0;
            }
            return action;
        }
    }
#endif
    if (code == PANEL_CONFIRM_KEY && STATE->owned && !STATE->suspended && our_page() &&
        rd8(0x139d7u) == STATE->open_depth && head_has_confirm() &&
        EDITOR->page < sizeof aprs_panel_actions) {
        unsigned displayed = displayed_panel_action();
#ifdef APRS_F_LAYOUT
        unsigned preview = layout_preview();
        if (preview && preview != EDITOR->shown_channel) return 0;
#endif
        /* The same OK zone belongs to Settings. A dial step or page
         * transition invalidates the old channel until the next draw. */
        if (EDITOR->page == EDITOR_CHANNEL &&
            (!EDITOR->shown_channel || EDITOR->shown_channel != EDITOR->channel + 1u))
            return action;
        if (displayed && displayed == aprs_panel_actions[EDITOR->page])
            code = displayed == PANEL_SELECT ? 4u : 1u;
    }
    /* The main page's buttons sit on the stock Version touch zones 1D:0A
     * (Auto, top right) and 1D:0C (Beacon, bottom right). They exist only
     * where a 1.26+ head draws them. */
    unsigned radar_touch=EDITOR->page==EDITOR_RADAR && head_has_adl() &&
        (code==0x0au || code==PANEL_CONFIRM_KEY);
    unsigned alternate_touch=EDITOR->page==EDITOR_ACTIVITY
        && head_has_adl() && code==0x0au;
    unsigned touch = EDITOR->page == EDITOR_STATUS && head_has_adl() &&
        (code == 0x0au || code == PANEL_CONFIRM_KEY) ? code : 0u;
    if(STATE->owned && !STATE->suspended && our_page() && rd8(0xce9u)==0x1du &&
       live_match && cls==0x1du && !detail &&
       (arrow || touch || radar_touch || alternate_touch || code==4u ||
        /* Opened from MENU, Settings is a stock menu screen: MENU and BACK
         * stay stock (leave / up a level). */
        (!(MENU_FROM_TOP(STATE) && EDITOR->page==EDITOR_SETTINGS) &&
         (code==1u || (EDITOR->page!=EDITOR_STATUS && code==8u)))) &&
       (event==0x21u || event==0x22u)) {
        if(event==0x21u && ctx.details_visible && ctx.service_ready && !STATE->controls.pressed) {
            STATE->controls.pressed=1;
            if(!aprs_settings_busy()) {
                struct aprs_settings *settings=aprs_settings_state();
                unsigned action;
                if (alternate_touch) { radio_key(code); return 0; }
                if (radar_touch) {
                    if (code==0x0a) {
                        aprs_editor_dial(EDITOR,1,1,&settings->draft);
                        return 0;
                    }
                    code=4;
                }
                if(arrow){
                    int delta = code == 6u ? -1 : 1;
                    if(EDITOR->page==EDITOR_VALUE)delta=-delta;
                    aprs_editor_dial(EDITOR,1,delta,&settings->draft);
                    return 0;
                }
                if (EDITOR->page>=EDITOR_ACTIVITY && (touch || code==4)) {
                    radio_key(touch);
                    return 0;
                }
                unsigned from_main=EDITOR->page==EDITOR_STATUS;
                if(from_main) reset_draft();
                if (EDITOR->page == EDITOR_SETTINGS) {
                    EDITOR->channel = aprs_channel;
                    EDITOR->shown_channel = 0;
                }
                action=aprs_editor_key(EDITOR,touch==0x0au?EDITOR_AUTO_BUTTON:touch?EDITOR_BEACON_BUTTON:
                    code==1?EDITOR_MENU:code==8?EDITOR_BACK:EDITOR_QUICK,&settings->draft);
                if(from_main && EDITOR->page==EDITOR_HEARD_DETAIL) {
                    unsigned k=selected_station();
                    if(k<HEARD->count) HEARD->detail=HEARD->entries[k];
                    else EDITOR->page=EDITOR_STATUS;
                }
                editor_action(action);
            }
        }
        return 0;
    }
    /* Live-qualified QUICK triple on the version text page is 1D 04 00.
     * Consume both press and hold while our marked view owns the page.
     * A stock screen sitting on top of ours fails the screen-id test, so its
     * keys stay stock's while we are suspended. */
    if ((event == 0x21u || event == 0x22u) && STATE->owned && !STATE->suspended &&
        rd16(0x13983u) == 0x56u && rd8(0xce9u) == 0x1du &&
        live_match && cls == 0x1du && code == 4 && !detail) {
        /* Commands come only from the list's displayed Auto TX row above;
         * an unqualified QUICK here is consumed and does nothing. */
        ++STATE->suppressed;
        return 0; /* never also dispatch stock QUICK */
    }
    return action;
}
static uint32_t heard_now(void)
{
    return rd32(BEACON_STATUS_ADDR + offsetof(struct beacon_status_timed, now_ms));
}

static void heard_tick(void)
{
    const uint32_t stride = sizeof(struct afsk_frame);
    const uint32_t receiver = 0x1b700u;
    uint32_t base, write, read;
    if(rd32(receiver)!=0x41525831u)return;
    base=rd32(receiver+0x24u);
    if(base<0x400u || base>0x20000u-stride*AFSK_SLOTS)return;
    write=rd32(receiver+0x28u);
    read=HEARD->read_index;
    if(write-read>AFSK_SLOTS)read=write-AFSK_SLOTS;
    while(read!=write){
        uint8_t frame[AFSK_MAX_FRAME];
        uint32_t address=base+(read%AFSK_SLOTS)*stride;
        unsigned size=rd16(address),i;
        if(size>=15u && size<=sizeof frame && rd16(address+2u)==(uint16_t)read){
            for(i=0;i<size;++i)frame[i]=rd8(address+4u+i);
            if(rd16(address)==size && rd16(address+2u)==(uint16_t)read){
                const struct aprs_config *own=&aprs_settings_active()->packet;
                char digi[APRS_VIEW_CALL];
                uint32_t now=heard_now();
                if(aprs_heard_own(frame,size,own->source.call,own->source.ssid,digi)){
                    for(i=0;i<APRS_VIEW_CALL;++i)side_state.heard_by[i]=digi[i];
                    ++traffic.own;
                    for (i=0;i<10;++i) traffic.echo[i]=digi[i];
                    side_state.heard_at=now;
                    side_state.event=ADL_EVENT_HEARD;
                    side_state.event_until=now+SIDE_EVENT_MS+500u;
                } else {
                    const int ais=ais_frame(frame,size);
                    int added=ais ? aprs_heard_object(HEARD,frame,size,now) : aprs_heard_add(HEARD,frame,size,now);
                    if (added && !ais) {
                        radio_packet(frame,size,&HEARD->entries[0]);
                        (void)aprs_heard_object(HEARD,frame,size,now);
                    }
                    if (added && !ais && message_packet(frame,size,HEARD->entries[0].call,now)) {
                        side_state.event=ADL_EVENT_MESSAGE;
                        side_state.event_until=now+SIDE_MESSAGE_MS;
                    } else if (added==1 && ((side_state.event!=ADL_EVENT_HEARD && side_state.event!=ADL_EVENT_MESSAGE) ||
                                            (int32_t)(now-side_state.event_until)>=0)) {
                        side_state.event=ADL_EVENT_STATION;
                        side_state.event_until=now+SIDE_EVENT_MS;
                    }
                }
            }
        }
        ++read;
    }
    HEARD->read_index=write;
    EDITOR->heard_count=(uint8_t)HEARD->count;
}

/* Mirrors the head's home gate (head_adl.c adl_home_paint): the home painter
 * runs ADL_SCREEN_HOME for classes 1-4 whenever dual-watch is set. side_home()
 * is the stricter MAIN condition, also requiring screen id 0 and depth 0. */
static int head_paints_home(void)
{
    unsigned cls = rd8(0xce9u);
    return cls >= 1 && cls <= 4 && (rd8(0xc94u + 0x68u) & 0x40u);
}
/* Dual-watch home with the selected APRS profile tuned. Only here is
 * the draw-list region ours to write (stock home never reads it). */
static int side_home(void)
{
    /* The head draws the home list for classes 1-4 whenever dual-watch is
     * set, so MAIN refreshes it for the same screens, overlays included. */
    return rd16(0x13983u) == 0 && head_paints_home() && !rd8(0x139d7u);
}
static int side_tuned(unsigned band)
{
    uint32_t hz = rd32(0x670u + 0x20u * band);
    return aprs_tuned(aprs_channel,hz);
}
static void side_dirty(void)
{
    wr8(0x12423u, (uint8_t)(rd8(0x12423u) | 1u)); /* stock delta sender picks up the change */
}
static void side_clear(void)
{
    if (rd8(ADL_RAM) == ADL_MAGIC0 && rd8(ADL_RAM + 1u) == ADL_MAGIC1) {
        wr8(ADL_RAM, 0);
        side_dirty();
    }
    side_state.shown = 0;
    side_state.crc = 0;
}
static void side_tick(void)
{
    /* The largest piece lives in private RAM: the stock main loop's stack
     * headroom is unmeasured. in/view match the Monitor page's stack use. */
    static struct adl_side model;
    struct aprs_view_input in;
    struct aprs_view view;
    unsigned band = tune.band, i, crc, previous;
    uint32_t now = heard_now();
    if (!side_home()) {
        /* Retain the home record across non-home classes (MENU 06, Version/
         * About 1D, INFORMATION 05), where the head will not paint it, so
         * returning home paints the side immediately instead of stock VFO.
         * Where the head does paint it (classes 1-4 + dual-watch with a
         * nonzero screen id or depth) MAIN is not refreshing it: ride out a
         * transition gap, but clear a gap that persists so ages can't freeze. */
        if (head_paints_home()) {
            if (!side_state.in_gap) {
                side_state.in_gap = 1;
                side_state.gap_since = now;
            } else if (rd8(ADL_RAM + 3u) == ADL_SCREEN_HOME &&
                       (uint32_t)(now - side_state.gap_since) >= SIDE_GAP_MS) {
                side_clear();
            }
        } else {
            side_state.in_gap = 0;
        }
        side_state.shown = 0;
        return;
    }
    side_state.in_gap = 0;
    unsigned failed=!tune.active && tune.failed && (int32_t)(tune.prompt_until-now)>0;
    if (!service_ready() || (!tune.active && !failed) || tune.legacy || !head_has_adl()) {
        side_clear();
        return;
    }
    if (side_state.shown && (uint32_t)(now - side_state.composed) < 250u) return;
    for (i = 0; i < sizeof model; ++i) ((uint8_t *)&model)[i] = 0;
    model.side = (uint8_t)band;
    model.station_count = (uint8_t)monitor_model(&in, model.stations, 0, 0, ADL_SIDE_STATIONS, &view);
    model.heard = (uint16_t)HEARD->count;
    model.unread = (uint8_t)messages_unread();
    if (model.station_count) model.packets = HEARD->entries[0].packets;
    for (i = 0; i < APRS_VIEW_COLS; ++i) {
        model.status[i] = view.rows[0][i];
        model.detail[i] = view.rows[1][i];
    }
    if (!in.rx_fault && !in.pending && (view.state==VIEW_OFF || view.state==VIEW_ARMED)) {
        const char *label=aprs_profiles[tune.wanted].name;
        const char *suffix=!aprs_tx_allowed(tune.wanted) ? "RX ONLY" :
            in.armed ? "AUTO ON" : "AUTO OFF";
        unsigned k=0;
        aprs_title(model.status,tune.wanted);
        if (!model.station_count) {
            while (*label) model.channel_name[k++]=*label++;
            model.channel_name[k]=0;
            model.rx_running=in.rx_valid && in.rx_state==1;
            const char *hint=band==focus() ? "Tap for controls  " : "Tap to focus  ";
            k=0;
            while (*hint) model.detail[k++]=*hint++;
        } else {
            while (*label) model.detail[k++]=*label++;
            model.detail[k++]=' ';
            model.detail[k++]=' ';
        }
        while (*suffix && k<APRS_VIEW_COLS) model.detail[k++]=*suffix++;
        model.detail[k]=0;
    }
    if ((int32_t)(now - side_state.event_until) < 0) {
        model.event = side_state.event;
        for (i = 0; i < APRS_VIEW_CALL; ++i) model.heard_by[i] = side_state.heard_by[i];
        model.heard_age_s = (now - side_state.heard_at) / 1000u;
    } else {
        side_state.event = ADL_EVENT_NONE;
    }
    /* Only band focus can hold a beacon while the side shows: a wrong
     * frequency on the APRS band removes the side itself (F3 shows APRS!). */
    model.warn = 0;
    if (in.runner_valid && in.pending && (in.armed || in.manual_pending) && in.wait_reason == WAIT_BAND) {
        const char *text = "Select ? to send  ";
        unsigned at = 0, unit;
        uint32_t age = (now - in.pending_since_ms) / 1000u;
        char digits[10];
        model.warn = 1;
        for (; text[at]; ++at) model.warn_text[at] = text[at] == '?' ? (char)('A' + band) : text[at];
        if (age >= 3600u) { age /= 3600u; unit = 'h'; } else if (age >= 60u) { age /= 60u; unit = 'm'; } else unit = 's';
        i = 0; do { digits[i++] = (char)('0' + age % 10u); age /= 10u; } while (age);
        while (i && at < APRS_VIEW_COLS - 1u) model.warn_text[at++] = digits[--i];
        model.warn_text[at++] = (char)unit;
        model.warn_text[at] = 0;
    }
    if (model.event == ADL_EVENT_MESSAGE) {     /* outranks a held-beacon warning while it shows */
        const struct inbox_message *m = &DRIVE->inbox.message[0];
        model.warn = 0;
        for (i = 0; i < APRS_VIEW_CALL; ++i) model.heard_by[i] = m->from[i];
        for (i = 0; i < sizeof model.warn_text - 1u && m->text[i]; ++i) model.warn_text[i] = m->text[i];
        model.warn_text[i] = 0;
    }
    if (failed) {
        model.station_count=model.heard=model.rx_running=0;
        model.detail[0]=model.channel_name[0]=0;
    }
    if (tune.prompt || !channel_ready()) {
        const char *message = tune.prompt ? (band ? "APRS again to move to A" : "APRS again to move to B") :
                              tune.failed==2 ? "Check FM restore" :
                              tune.failed ? "Need idle FM VFO or MR" :
                              tune.restoring ? "Restoring FM..." : "Tuning APRS...";
        model.warn=1;
        model.event=ADL_EVENT_NONE;
        for (i=0; message[i]; ++i) model.warn_text[i]=message[i];
        model.warn_text[i]=0;
    }
    previous = rd8(ADL_RAM) == ADL_MAGIC0 && rd8(ADL_RAM + 3u) == ADL_SCREEN_HOME ? side_state.crc : 0x10000u;
    /* Composed in place. Every caller of the stock sender FFF8F81C is
     * foreground (main loop FFF63B9C/FFF63D29, apply routines, startup sync
     * FFF8F79A); no vector reaches it, so it never sees a half-built list. */
    if (!adl_home(&model, ADL_RECORD, 0)) { side_dirty(); side_state.shown = 0; return; }
    side_state.composed = now;
    side_state.side = (uint8_t)band;
    side_state.warn = model.warn;
    side_state.shown = 1;
    crc = (unsigned)(rd8(ADL_RAM + 6u) | rd8(ADL_RAM + 7u) << 8);
    side_state.crc = (uint16_t)crc;
    if (crc != previous) side_dirty();
}
/* Touch codes the stock head sends for the half of the MAIN side, left or right alike; the other
 * half has its own set, which selects that side. 1F is the frequency of a VFO.
 * `tools/headsim/home_drill.py --touch` prints both. */
static int main_side_touch(unsigned code)
{
    static const uint8_t codes[] = {0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x1c, 0x1f};
    unsigned i;
    for (i = 0; i < sizeof codes; ++i) if (codes[i] == code) return 1;
    return 0;
}
void aprs_ui_tick(void)
{
    const struct aprs_control_context ctx = {0, 0, 0};
    unsigned depth = rd8(0x139d7u);
    init();
#ifdef COMPANION
    modchip_tick();
    remote_tick(heard_now());
#endif
    if (service_ready()) radio_tick(heard_now());
    heard_tick();
    if (!rd8(0x12046u) && !rd8(0x12047u) && !rd8(0x12048u)) {
        STATE->module_press_claimed = 0;
        (void)aprs_controls_step(&STATE->controls, UI_RELEASE, &ctx);
    }
    if (STATE->owned) {
        if (!our_page()) {
            /* Something replaced our page. The stack depth separates the two
             * cases: a stock screen pushed *over* ours raises depth above the
             * level we recorded when we opened, so we suspend and take the page
             * back when it reappears; Back pops our own entry, so depth is at or
             * below that level and the view is gone for real. Never re-push from
             * here: resuming is not opening. */
            if (!STATE->suspended && depth > STATE->open_depth) {
                STATE->suspended = 1;
                ++STATE->suspends;
                STATE->last_screen = rd16(0x13983u);
                STATE->last_depth = (uint16_t)depth;
                STATE->displayed_command = 0; /* nothing of ours is on the panel */
            } else if (depth <= STATE->open_depth) {
                leave(&ctx);
            }
            /* Suspended with a deeper stack: still covered. Keep waiting. */
        } else if (depth != STATE->open_depth) {
            /* Screen 0x56 at any other depth is not the entry we opened (stock
             * can push its own Version page). Never adopt another instance. */
            leave(&ctx);
        } else if (STATE->suspended) {
            STATE->suspended = 0;
            ++STATE->resumes;
        }
    }
    menu_adopt();
    if (STATE->pending_open>=3u) {
        unsigned band=STATE->pending_open-3u;
        STATE->pending_open=0;
        if (side_home() && pending_home_entry() && head_has_adl() && service_ready() && focus()==band)
            toggle_channel(band,heard_now());
    }
    if (STATE->pending_open) {
        unsigned from_side = STATE->pending_open == 2u;
        STATE->pending_open = 0;
        if ((from_side ? side_home() : pending_home_entry()) && service_ready()) {
            STATE->owned = 1;
            STATE->suspended = 0;
            STOCK_PUSH(0x56, 0);
            if (our_page()) {
                STATE->open_depth = rd8(0x139d7u);
                ++STATE->opens;
                /* Open on Auto TX: OK then does what QUICK did on the old
                 * Monitor page. Beacon now (an immediate TX) needs a move. */
                EDITOR->page = EDITOR_STATUS;
                EDITOR->dial_valid=0;
                if (!from_side && !tune.active
#if defined(INTEGRATED_BUILD) || defined(APRS_UI_HOST_TEST)
                    && !owned_module()
#endif
                ) begin_channel(focus(),1,heard_now());
                EDITOR->item=0;
                EDITOR->selected = MAIN_AUTO;
            } else {
                STATE->owned = 0;
            }
        }
        if (!STATE->owned) leave(&ctx);
    }
    {
        uint8_t d[2]={rd8(0x12049u),rd8(0x1204au)};unsigned i;
        for(i=0;i<2;++i) {
            int delta=(int)(int8_t)(uint8_t)(d[i]-EDITOR->last_dial[i]);
#if defined(INTEGRATED_BUILD) || defined(APRS_UI_HOST_TEST)
            const struct ram_ui_module *module = owned_module();
            if (module) {
                if (delta && EDITOR->dial_valid && visible_module())
                    module_input(module, delta < 0 ? MODULE_UI_PREVIOUS : MODULE_UI_NEXT,
                                 delta < 0 ? -delta : delta);
            } else
#endif
            if(EDITOR->dial_valid && STATE->owned && !STATE->suspended && our_page() &&
               EDITOR->page!=EDITOR_HEARD_DETAIL && EDITOR->page!=EDITOR_DETAILS && !aprs_settings_busy()) {
                if (delta && tune.active && i==tune.band && EDITOR->page==EDITOR_STATUS) {
                    dial_channel(delta,heard_now());
                } else {
                    aprs_editor_dial(EDITOR,i,delta,&aprs_settings_state()->draft);
                }
            }
            EDITOR->last_dial[i]=d[i];
        }
        EDITOR->dial_valid=1;
    }
    channel_tick(heard_now());
    keep_tick(heard_now());
    if (!STATE->owned) side_tick();
    else side_state.shown = 0;
    if (!STATE->owned) {
        char mark = ' ';
        if (service_ready()) {
            unsigned flags = rd16(BEACON_STATUS_ADDR + offsetof(struct beacon_status, flags));
            unsigned wait = rd16(BEACON_STATUS_ADDR + offsetof(struct beacon_status, reserved));
            unsigned armed = rd32(BEACON_STATUS_ADDR + offsetof(struct beacon_status, armed)) != 0;
            /* The label stays plain "APRS"; the home side shows armed state.
             * A due beacon held by radio setup (TX band or frequency) needs the
             * operator, so it still marks the key from home. */
            if ((armed || (flags & BEACON_MANUAL)) && (flags & BEACON_PENDING) &&
                (wait == WAIT_BAND || wait == WAIT_FREQUENCY))
                mark = '!';
        }
        if (!tune.active && tune.failed && (int32_t)(tune.prompt_until-heard_now())>0) mark='!';
        unsigned key = current_home_key();
        if (home_entry(key)) aprs_home_badge_at(mark, key);
    }
}
/* Monitor model shared by the APRS page and the home APRS side: the status
 * input plus Last Heard entries first..first+max-1 with range in the
 * operator's unit. Returns the number of stations filled. */
static unsigned monitor_model(struct aprs_view_input *in, struct aprs_view_station *stations,
                              const uint8_t *order, unsigned first, unsigned max, struct aprs_view *view)
{
    struct aprs_input fix;
    struct aprs_coordinate from;
    unsigned have_fix, n, r, c, km = stock_km();
    uint32_t now = heard_now();
    aprs_dashboard_input(in);
    in->tx_band = tune.active ? 'A'+tune.band : '-';
    n = first < HEARD->count ? HEARD->count - first : 0;
    if (n > max) n = max;
    for (have_fix = 0, r = 0; r < n; ++r) have_fix |= HEARD->entries[order ? order[first + r] : first + r].has_position;
    /* One coherent live fix per paint, and only when a row can use it. */
    have_fix = have_fix && aprs_gps_snapshot(&fix, rd8);
    if (have_fix) aprs_geo_from_fix(&fix, &from);
    for (r = 0; r < n; ++r) {
        const struct aprs_heard_entry *e = &HEARD->entries[order ? order[first + r] : first + r];
        struct aprs_view_station *s = &stations[r];
        for (c = 0; c < APRS_VIEW_CALL; ++c) s->call[c] = c + 1u < APRS_VIEW_CALL ? e->call[c] : 0;
        s->age_s = (now - e->time_ms) / 1000u;
        s->has_range = 0;
        s->km = (uint8_t)km;
        s->range_tenths = s->bearing_deg = 0;
        if (e->has_position && have_fix) {
            unsigned range, bearing;
            aprs_geo_range(&from, &e->position, &range, &bearing);
            s->range_tenths = aprs_view_distance(range, km);
            s->bearing_deg = (uint16_t)bearing;
            s->has_range = 1;
        }
    }
    aprs_view_monitor(in, stations, n < APRS_VIEW_STATIONS ? n : APRS_VIEW_STATIONS, view);
    return n;
}
/* Entry numbers in displayed order: newest first, or nearest first with the
 * stations that have no position after them, still newest first. */
static unsigned list_order(uint8_t order[APRS_HEARD_CAPACITY])
{
    struct aprs_input fix;
    struct aprs_coordinate from;
    uint32_t range[APRS_HEARD_CAPACITY];
    unsigned count = HEARD->count, i, j, sort = LIST->nearest && aprs_gps_snapshot(&fix, rd8);
    if (count > APRS_HEARD_CAPACITY) count = APRS_HEARD_CAPACITY;
    if (sort) aprs_geo_from_fix(&fix, &from);
    for (i = 0; i < count; ++i) {
        unsigned km10 = 0, bearing;
        uint32_t key = 0;
        if (sort) {
            key = 0xffffffffu;
            if (HEARD->entries[i].has_position) {
                aprs_geo_range(&from, &HEARD->entries[i].position, &km10, &bearing);
                key = km10;
            }
        }
        for (j = i; j && range[j-1] > key; --j) { range[j] = range[j-1]; order[j] = order[j-1]; }
        range[j] = key;
        order[j] = (uint8_t)i;
    }
    return count;
}
static int listed(const struct aprs_heard_entry *e)
{
    return LIST->call[0] && e->object == LIST->object && same_call(e->call, LIST->call);
}
/* The entry behind the highlight: the station that was drawn there, or the
 * one at that row when the dial moved since. HEARD->count when gone. */
static unsigned selected_station(void)
{
    uint8_t order[APRS_HEARD_CAPACITY];
    unsigned count = list_order(order), i, row = EDITOR->selected - MAIN_STATIONS;
    if (LIST->at == EDITOR->selected && LIST->call[0]) {
        for (i = 0; i < count; ++i) if (listed(&HEARD->entries[i])) return i;
        return HEARD->count;
    }
    return row < count ? order[row] : HEARD->count;
}
static unsigned armed_code(void)
{
    return rd32(BEACON_STATUS_ADDR+offsetof(struct beacon_status,armed))?1u:
        (rd16(BEACON_STATUS_ADDR+offsetof(struct beacon_status,flags))&BEACON_MANUAL)?2u:
        rd8(BEACON_STATUS_ADDR+offsetof(struct beacon_status,phase))==BEACON_PHASE_FAULT?3u:0u;
}
/* Main APRS page: Last Heard (status title, five stations) in page rows
 * 0 and 2..6, and the Auto / Beacon button state for the draw list. */
static struct adl_buttons buttons;   /* private RAM: read by aprs_ui_page */
static void main_rows(uint8_t *buf)
{
    struct aprs_view_input in;
    struct aprs_view_station stations[EDITOR_LIST_ROWS];
    struct aprs_view view;
    char line[PAGE_COLS + 1];
    uint8_t order[APRS_HEARD_CAPACITY];
    unsigned count = list_order(order), first, n, i, c, armed = armed_code();
    uint32_t now = heard_now();
    EDITOR->heard_count = (uint8_t)count;
    /* Keep the highlight on the same station however the list moved. */
    if (EDITOR->selected >= MAIN_STATIONS && LIST->at == EDITOR->selected && LIST->call[0])
        for (i = 0; i < count; ++i)
            if (listed(&HEARD->entries[order[i]])) { EDITOR->selected = (uint8_t)(MAIN_STATIONS + i); break; }
    if (EDITOR->selected >= MAIN_COUNT(EDITOR)) EDITOR->selected = MAIN_AUTO;
    LIST->call[0] = 0;
    if (EDITOR->selected >= MAIN_STATIONS) {
        const struct aprs_heard_entry *e = &HEARD->entries[order[EDITOR->selected - MAIN_STATIONS]];
        for (i = 0; i < sizeof LIST->call; ++i) LIST->call[i] = e->call[i];
        LIST->object = e->object;
    }
    LIST->at = EDITOR->selected;
    first = EDITOR->selected >= MAIN_STATIONS ? EDITOR->selected - MAIN_STATIONS : 0;
    first -= first % EDITOR_LIST_ROWS;
    n = monitor_model(&in, stations, order, first, EDITOR_LIST_ROWS, &view);
    /* The title names the list; the buttons carry armed state and countdown.
     * Anything that needs the operator (a wait, fault, TX, notice) takes it. */
    if ((view.state == VIEW_OFF || view.state == VIEW_ARMED) && !in.pending) {
        const char *title = !tune.active ? "Press APRS on Home" :
            !channel_ready() ? "Tuning APRS..." : 0;
        if (title) {
            for (c = 0; title[c]; ++c) line[c] = title[c];
            line[c] = 0;
        } else aprs_title(line,aprs_channel);
    } else {
        for (c = 0; c < PAGE_COLS; ++c) line[c] = view.rows[0][c];
        line[PAGE_COLS] = 0;
    }
    aprs_editor_row(buf, 0, EDITOR->notice[0] ? EDITOR->notice : line);
    aprs_editor_row(buf, 1, "APRS MENU / BACK: STATUS");
    for (i = 0; i < EDITOR_LIST_ROWS; ++i) {
        for (c = 0; c < PAGE_COLS; ++c) line[c] = ' ';
        line[PAGE_COLS] = 0;
        if (i < n) {
            aprs_view_station_row(line + 2, &stations[i]);
            if (first + i + MAIN_STATIONS == EDITOR->selected) line[0] = '>';
        } else if (!count && !i) {
            const char *empty = "No stations heard yet";
            for (c = 0; empty[c]; ++c) line[c + 2] = empty[c];
        } else if (!count && i==4) {
            const char *hint = tune.band ? "B channel   A list" : "A channel   B list";
            for (c = 0; hint[c]; ++c) line[c + 2] = hint[c];
        }
        aprs_editor_row(buf, i + 2u, line);
    }
    /* Buttons. Each records what it shows; a press acts on that, never on
     * a fresh toggle. Nothing acts while settings save. */
    buttons.owner=tune.active ? tune.band : APRS_NONE;
    buttons.focus = EDITOR->selected == MAIN_AUTO ? 1u : EDITOR->selected == MAIN_SEND ? 2u : 0u;
    buttons.auto_state = armed == 1 ? ADL_AUTO_ON : armed == 3 ? ADL_AUTO_FAULT : ADL_AUTO_OFF;
    EDITOR->displayed_auto = armed == 1 ? 'D' : 'A';
    buttons.count[0] = 0;
    if (armed == 1 && view.countdown_valid) {
        uint32_t s = view.next_seconds;
        c = 0;
        if (s >= 600u) s = 599u;
        buttons.count[c++] = (char)('0' + s / 60u);
        buttons.count[c++] = ':';
        buttons.count[c++] = (char)('0' + s % 60u / 10u);
        buttons.count[c++] = (char)('0' + s % 10u);
        buttons.count[c] = 0;
    } else if (armed == 1) {
        buttons.count[0] = 'o'; buttons.count[1] = 'n'; buttons.count[2] = 0;
    }
    if (EDITOR->sent_ms && (uint32_t)(now - EDITOR->sent_ms) < 3000u) {
        buttons.beacon_state = ADL_BEACON_SENT; EDITOR->displayed_beacon = 0;
    } else if (armed == 2) {
        buttons.beacon_state = ADL_BEACON_QUEUED; EDITOR->displayed_beacon = 'C'; /* not armed: cancel only */
    } else if (rd16(BEACON_STATUS_ADDR+offsetof(struct beacon_status,flags)) & BEACON_MANUAL) {
        buttons.beacon_state = ADL_BEACON_QUEUED; EDITOR->displayed_beacon = 0;   /* armed: keep Auto */
    } else {
        buttons.beacon_state = ADL_BEACON_READY; EDITOR->displayed_beacon = 'N';
    }
    if (aprs_settings_busy() || !tx_channel()) {
        EDITOR->displayed_auto = EDITOR->displayed_beacon = 0;
        buttons.beacon_state = !channel_ready() || !aprs_tx_allowed(aprs_channel) ? ADL_BEACON_RX_ONLY : ADL_BEACON_WAIT;
    }
    buttons.info[0][0] = 'T'; buttons.info[0][1] = 'X'; buttons.info[0][2] = ' ';
    buttons.info[0][3] = in.tx_band ? in.tx_band : '?'; buttons.info[0][4] = 0;
    {
        unsigned sent = rd16(BEACON_STATUS_ADDR + offsetof(struct beacon_status, frames)), k = 0;
        char digits[6];
        c = 0;
        do { digits[k++] = (char)('0' + sent % 10u); sent /= 10u; } while (sent && k < 5u);
        while (k) buttons.info[1][c++] = digits[--k];
        buttons.info[1][c++] = ' '; buttons.info[1][c++] = 's'; buttons.info[1][c++] = 'e';
        buttons.info[1][c++] = 'n'; buttons.info[1][c++] = 't'; buttons.info[1][c] = 0;
    }
}
#ifdef APRS_UI_HOST_TEST
#define BUILD ((const struct build_id *)(aprs_ui_test_ram + 0x4a0u))
#else
#define BUILD ((const struct build_id *)BUILD_ID_ADDR)
#endif
/* The display list fits even with all twelve contacts. Use page rows
 * for the legend so its cost is independent of callsign length. */
static void radar_page(uint8_t *buf)
{
    static const unsigned ranges[] = {2,10,25,50,100};
    static const char *const labels[] = {"2","10","25","50","100"};
    struct adl_builder b;
    struct aprs_input fix;
    struct aprs_coordinate from;
    unsigned valid = aprs_gps_snapshot(&fix,rd8), km = stock_km();
    unsigned scale = ranges[EDITOR->zoom] * 10u;
    unsigned rotation=valid && DRIVE->heading_up && DRIVE->moving ? DRIVE->course : 0;
    unsigned count = 0, i, pick, at = 0, positioned = 0;
    uint32_t now = heard_now();
    char line[27]="RADAR   ";
    if (valid && DRIVE->heading_up && DRIVE->moving) {
        const char *label="TRACK   ";
        for (i=0;i<8;++i) line[i]=label[i];
    }
    at=8;
    struct { uint8_t index, x, y; uint16_t range, bearing; } points[APRS_HEARD_CAPACITY];

    EDITOR->radar_valid = 0;
    /* Clear labels left by a previous selection before drawing an empty scope. */
    for (i=2; i<=6; ++i) aprs_editor_row(buf,i,"");
    if (valid) aprs_geo_from_fix(&fix,&from);
    for (i=0; valid && i<HEARD->count; ++i) {
        const struct aprs_heard_entry *e = &HEARD->entries[i];
        unsigned range, bearing;
        if (!e->has_position || aprs_heard_position_age(e,now) >= APRS_HEARD_POSITION_MS) continue;
        aprs_geo_range(&from,&e->position,&range,&bearing);
        range = aprs_view_distance(range,km);
        ++positioned;
        if (range > 1000u) continue;
        while (EDITOR->auto_range && scale<range) scale=ranges[++EDITOR->zoom]*10u;
        if (range > scale) continue;
        points[count].index = (uint8_t)i;
        points[count].range = (uint16_t)range;
        points[count].bearing = (uint16_t)bearing;
        ++count;
    }
    if (count) EDITOR->auto_range=0;
    for (i=0; i<count; ++i) {
        int x,y;
        aprs_geo_offset((points[i].bearing+360u-rotation)%360u,
                        (points[i].range*49u + scale/2u)/scale,&x,&y);
        points[i].x=(uint8_t)(61+x);
        points[i].y=(uint8_t)(68+y);
    }
    EDITOR->visible = (uint8_t)count;
    pick = count ? EDITOR->contact % count : 0;
    EDITOR->contact = (uint8_t)pick;
    adl_begin(&b,ADL_RECORD,ADL_SCREEN_PANEL);
    adl_rect(&b,ADL_CLEAR,0,0,PANEL_CONTENT_WIDTH,128);
    adl_circle(&b,61,68,49);
    adl_circle(&b,61,68,25);
    int nx,ny;
    aprs_geo_offset(360u-rotation,53,&nx,&ny);
    adl_text(&b,(unsigned)(56+nx),(unsigned)(62+ny),10,ADL_STYLE(12,1,0),"N");
    adl_rect(&b,ADL_FILL,57,68,9,1);
    adl_rect(&b,ADL_FILL,61,64,1,9);
    for (i=0; i<count; ++i) {
        const struct aprs_heard_entry *e = &HEARD->entries[points[i].index];
        unsigned x = points[i].x, y = points[i].y;
        unsigned r = aprs_heard_position_age(e,now) < 300000u ? 2u : 1u;
        if (e->motion==255) adl_circle(&b,x,y,4);
        else if (e->repeated) adl_circle(&b,x,y,r);
        else adl_rect(&b,ADL_FILL,x-r,y-r,2*r+1,2*r+1);
        if (i==pick) {
            adl_circle(&b,x,y,6);
            if (e->motion && e->motion!=255) {
                int dx,dy;
                for (unsigned j=7;j<=10;++j) {
                    aprs_geo_offset((e->motion-1u)*2u+360u-rotation,j,&dx,&dy);
                    adl_rect(&b,ADL_FILL,(unsigned)((int)x+dx),(unsigned)((int)y+dy),2,2);
                }
            }
        }
    }
    for (i=0; labels[EDITOR->zoom][i]; ++i) line[at++]=labels[EDITOR->zoom][i];
    line[at++]=' '; line[at++]=km?'k':'m'; line[at++]=km?'m':'i'; line[at]=0;
    aprs_editor_row(buf,0,line);
    if (!count) {
        if (!tune.active || !side_tuned(tune.band)) {
            aprs_editor_row(buf,2,!tune.active ? "Press APRS on Home" : tune.band ? "B off channel" : "A off channel");
            aprs_editor_row(buf,3,aprs_profiles[aprs_channel].name);
        } else if (!valid) aprs_editor_row(buf,2,"Waiting for GPS");
        else if (positioned) {
            aprs_editor_row(buf,2,"Outside range");
            aprs_editor_row(buf,3,scale<1000u?"A to zoom out":"Beyond max");
        } else if (!HEARD->count) aprs_editor_row(buf,2,"Waiting for RX");
        else aprs_editor_row(buf,2,"No recent positions");
    }
    if (count) {
        struct aprs_view_station s = {0};
        HEARD->detail = HEARD->entries[points[pick].index];
        s.has_range=1; s.km=(uint8_t)km;
        s.age_s=(now-HEARD->detail.time_ms)/1000u;
        s.range_tenths=points[pick].range;
        s.bearing_deg=points[pick].bearing;
        for(i=0;i<26;++i) line[i]=' ';
        line[26]=0;
        aprs_view_station_row(line,&s);
        aprs_editor_row(buf,2,HEARD->detail.call);
        aprs_editor_row(buf,3,line+10);
        {
            const char *kind=HEARD->detail.motion==255?"Weather":HEARD->detail.object?"Object":HEARD->detail.repeated ? "Via digi" : "Direct";
            unsigned n=0;
            while (*kind) line[n++]=*kind++;
            line[n]=line[n+1]=' ';
            aprs_heard_speed(line+n+2,&HEARD->detail,km);
            aprs_editor_row(buf,4,line);
        }
    }
    aprs_editor_row(buf,5,"A zoom   B station");
    aprs_editor_row(buf,6,count?"QUICK info":"");
    for (i=0;i<6;++i)
        adl_row(&b,125,5+i*20,ADL_STYLE(i==1 && count ? 5 : 12,0,0),i ? i+1 : 0,0);
    if (count) {
        adl_rect(&b,ADL_FILL,224,18,56,28);
        adl_rect(&b,ADL_FILL,224,98,56,28);
        adl_text(&b,225,23,56,ADL_STYLE(12,1,1),"NEXT");
        adl_text(&b,225,105,56,ADL_STYLE(12,1,1),"OPEN");
    }
    if (adl_end(&b,0) && count) EDITOR->radar_valid=1;
}

/* About: our draw list over the stock Version page. The page is tagged so the
 * head runs the list; the stock rows stay underneath for a head without it. */
static void about_page(uint8_t *buf)
{
    static struct adl_about about;   /* private RAM, like the side model */
    const struct aprs_call *own = &aprs_settings_active()->packet.source;
    unsigned i, n = 0, previous = rd8(ADL_RAM) == ADL_MAGIC0 && rd8(ADL_RAM + 3u) == ADL_SCREEN_PANEL ?
        (unsigned)(rd8(ADL_RAM + 6u) | rd8(ADL_RAM + 7u) << 8) : 0x10000u;
    for (i = 0; i < sizeof about; ++i) ((uint8_t *)&about)[i] = 0;
    for (i = 0; i < 6u && own->call[i]; ++i) about.call[n++] = own->call[i];
    if (n && own->ssid) {
        about.call[n++] = '-';
        if (own->ssid >= 10u) about.call[n++] = '1';
        about.call[n++] = (char)('0' + own->ssid % 10u);
    }
    about.release = BUILD->release;
    about.commit = BUILD->commit;
    if (rd8(0x12038u) == '1') {
        about.head[0] = '1'; about.head[1] = '.';
        about.head[2] = (char)rd8(0x12039u); about.head[3] = (char)rd8(0x1203au);
    } else {
        about.head[0] = '?';
    }
    about.heard = (uint16_t)HEARD->count;
    about.sent = rd16(BEACON_STATUS_ADDR + offsetof(struct beacon_status, frames));
    about.uptime_s = heard_now() / 1000u;
    about.armed = rd32(BEACON_STATUS_ADDR + offsetof(struct beacon_status, armed)) != 0;
    ui_panel_mark(buf, PANEL_DETAIL);
    if (!adl_about(&about, ADL_RECORD)) return;
    if ((unsigned)(rd8(ADL_RAM + 6u) | rd8(ADL_RAM + 7u) << 8) != previous) side_dirty();
}
#include "radio_pages.h"
static void ui_page_body(uint8_t *buf);
void aprs_ui_page(uint8_t *buf)
{
#ifdef COMPANION
    if (modchip_screen()) { modchip_ui_page(buf); return; }
#endif
    ui_page_body(buf);
    if (STATE->magic == APRS_UI_MAGIC && STATE->owned && !STATE->suspended && our_page() &&
        rd8(0x139d7u) == STATE->open_depth && ui_panel_kind(buf)) {
        unsigned previous = rd8(ADL_RAM) == ADL_MAGIC0 ? (unsigned)(rd8(ADL_RAM + 6u) | rd8(ADL_RAM + 7u) << 8) : 0x10000u;
        /* In place; an invalid page leaves no record. */
        if (EDITOR->page == EDITOR_STATUS) (void)adl_main(buf, &buttons, ADL_RECORD);
        else if (EDITOR->page == EDITOR_RADAR && head_has_adl()) radar_page(buf);
        else if (EDITOR->page==EDITOR_WX && DRIVE->graph && head_has_adl()) weather_graph(buf);
        else if (EDITOR->page>=EDITOR_ACTIVITY && head_has_adl()) radio_panel();
        else (void)adl_panel(buf, ADL_RECORD);
        if (rd8(ADL_RAM) == ADL_MAGIC0 && (unsigned)(rd8(ADL_RAM + 6u) | rd8(ADL_RAM + 7u) << 8) != previous)
            side_dirty();   /* a button can change while the rows do not */
    } else if (STATE->magic == APRS_UI_MAGIC && !STATE->owned && our_page() && rd8(0xce9u) == 0x1du &&
               head_has_adl() && buf[0] == 9 && buf[1] == 85 && buf[2] == 0) {
        about_page(buf);    /* the stock Version page, opened from the radio's menu */
    } else if (rd8(ADL_RAM) == ADL_MAGIC0 && rd8(ADL_RAM + 1u) == ADL_MAGIC1 &&
               rd8(ADL_RAM + 3u) == ADL_SCREEN_PANEL) {
        wr8(ADL_RAM, 0);  /* anything else keeps the stock painter */
        side_dirty();
    }
}
static void ui_page_body(uint8_t *buf)
{
    unsigned i;
    /* The stock builder leaves bytes 6 and 7 alone. Remove a retained tag
     * before checking whether this screen instance belongs to APRS. */
    if (buf[6] == APRS_HEAD_TITLE_TAG_LO && buf[7] == APRS_HEAD_TITLE_TAG_HI) {
        if (ui_panel_kind(buf)) buf[5] = 0;
        buf[6] = buf[7] = 0;
    }
    menu_adopt();
    if (STATE->magic != APRS_UI_MAGIC || !STATE->owned || STATE->suspended || !our_page()) return;
#if defined(INTEGRATED_BUILD) || defined(APRS_UI_HOST_TEST)
    {
        const struct ram_ui_module *module = owned_module();
        if (module) {
            uint8_t *marker = buf + PAGE_HDR + PAGE_COLS;
#ifdef APRS_UI_HOST_TEST
            aprs_ui_test_module_page(buf, 0);
#else
            ((void (*)(uint8_t *, struct overlay *))module->base.page)(buf, 0);
#endif
            for (i = 0; i < PAGE_COLS; ++i)
                marker[i] = i < sizeof module_marker - 1u ? (uint8_t)module_marker[i] : ' ';
            if (head_has_confirm() && ui_panel_kind(buf) && ui_panel_kind(buf) != PANEL_DETAIL)
                buf[5] |= PANEL_SELECT;
            STATE->displayed_command = 0;
            return;
        }
    }
#endif
    if (rd8(0x139d7u) == STATE->open_depth && buf[0] == 9 && buf[1] == 85 && buf[2] == 0) {
        if (EDITOR->page < sizeof aprs_panel_kinds) {
            ui_panel_mark(buf, aprs_panel_kinds[EDITOR->page]);
            if (head_has_confirm() && !aprs_settings_busy() &&
                (EDITOR->page != EDITOR_HEARD || HEARD->count) &&
                (EDITOR->page != EDITOR_CHANNEL || (channel_ready() && tune_idle() &&
                 EDITOR->channel != aprs_channel)))
                buf[5] |= aprs_panel_actions[EDITOR->page];
        }
    }
    if(EDITOR->page==EDITOR_ACTIONS || EDITOR->page==EDITOR_HEARD) EDITOR->page=EDITOR_STATUS; /* retired */
    if (EDITOR->page>=EDITOR_ACTIVITY) {
        radio_rows(buf);
        STATE->displayed_command=0;
        return;
    }
    if (EDITOR->page == EDITOR_RADAR) {
        for (i=0;i<7;++i) aprs_editor_row(buf,i,"");
        aprs_editor_row(buf,1,"APRS MENU / BACK: STATUS");
        aprs_editor_row(buf,0,"Radar needs head 1.26+");
        STATE->displayed_command=0;
        return;
    }
    if(EDITOR->page==EDITOR_HEARD_DETAIL){
        struct aprs_input fix;
        struct aprs_coordinate from;
        const struct aprs_coordinate *position=NULL;
        if(EDITOR->page==EDITOR_HEARD_DETAIL && HEARD->detail.has_position &&
           aprs_gps_snapshot(&fix,rd8)){
            aprs_geo_from_fix(&fix,&from);
            position=&from;
        }
        aprs_heard_render(EDITOR,HEARD,heard_now(),position,stock_km(),buf);
        STATE->displayed_command=0;
        return;
    }
    if(EDITOR->page==EDITOR_DETAILS){
        /* Rows 0,2..5 stay the dashboard's counters; only the binding rows change. */
        static const char marker[]="APRS MENU / BACK: STATUS";
        for(i=0;i<PAGE_COLS;++i){
            buf[PAGE_HDR+PAGE_COLS+i]=i<sizeof marker-1?(uint8_t)marker[i]:' ';
            buf[PAGE_HDR+PAGE_COLS*6u+i]=' ';
        }
        STATE->displayed_command=0;
        return;
    }
    if(EDITOR->page!=EDITOR_STATUS) {
        struct aprs_settings *settings=aprs_settings_state();
        if (EDITOR->page == EDITOR_CHANNEL) EDITOR->notice[0] = 0; /* show the frequency and live state */
        else if(settings->status==SETTINGS_FAILED) aprs_editor_notice(EDITOR,"Save failed: old kept");
#ifdef APRS_F_SWAP
#ifdef APRS_F_LAYOUT
        else if (settings->status == SETTINGS_SAVED && !layout_saved(BOOT_LAYOUT) &&
#else
        else if (settings->status == SETTINGS_SAVED && current_home_key() != aprs_settings_home_key() &&
#endif
                 (!EDITOR->notice[0] || EDITOR->notice[0] == 'S'))
            aprs_editor_notice(EDITOR,"Saved. Restart for pin");
#endif
        else if(settings->status==SETTINGS_SAVED && EDITOR->notice[0]=='S') aprs_editor_notice(EDITOR,"Settings saved");
        else if(settings->status==SETTINGS_RAM && EDITOR->notice[0]=='S') aprs_editor_notice(EDITOR,"RAM only: resets at boot");
        EDITOR->heading_up=DRIVE->heading_up;
        EDITOR->nearest=LIST->nearest;
        EDITOR->unread=(uint8_t)messages_unread();
        aprs_editor_render(EDITOR,&settings->draft,armed_code(),
            settings->status | (aprs_preferences_equal(&settings->draft,&settings->active) &&
#ifdef APRS_F_LAYOUT
                layout_saved(EDITOR->layout) &&
#endif
                EDITOR->home_key == aprs_settings_home_key() ? 0u : 0x80u),buf);
#ifdef APRS_F_LAYOUT
        if (EDITOR->page == EDITOR_SETTINGS || EDITOR->page == EDITOR_VALUE)
            EDITOR->shown_channel = (uint8_t)layout_preview();
#endif
        if (EDITOR->page==EDITOR_CHANNEL) {
            unsigned selectable = ui_panel_action(buf) == PANEL_SELECT;
            EDITOR->shown_channel = selectable ? (uint8_t)(EDITOR->channel+1) : 0;
            aprs_editor_row(buf,4,!tune.active ? "Press APRS on Home" : !channel_ready() ?
                            "Tuning APRS..." : !tune_idle() ? "Disarm AUTO / wait idle" :
                            EDITOR->channel == aprs_channel ? (tune.band ? "Current on B" : "Current on A") :
                            tune.band ? "Preview for B" : "Preview for A");
            aprs_editor_row(buf,6,selectable ? "OK or QUICK" :
                !head_has_confirm() && channel_ready() && tune_idle() &&
                EDITOR->channel != aprs_channel ? "QUICK to select" : "BACK to settings");
        }
        STATE->displayed_command=0;
        return;
    }
    main_rows(buf);
    STATE->displayed_command = 0;
}

/* Top MENU page (screen 1). The stock builder labels each cell with label
 * row id-1, so our {1, 0x56} item would read "Version". Point that one cell
 * at label row 1, which head 1.27 names APRS. Cells are 4-byte records
 * {01, row LE16, ..} from D24 (block +0x90); the working list is 11068
 * (3 bytes per item), count BF26, first visible BF20, cells per page BF24. */
#define MENU_LIST 0x11068u
#define MENU_CELLS 0xd24u
#define APRS_MENU_ROW 1u
#ifdef COMPANION
/* Slots (menu_slots.h): our own MENU entries, named by text MAIN writes into
 * the display block. Each opens its own screen. Head 1.28+ only. */
static const struct { uint16_t screen; uint8_t row; char text[MENU_SLOT_BYTES]; } menu_slots[] = {
    {MODCHIP_SCREEN, MENU_SLOT_ROW0, "MODCHIP\0\0\0\0\0" "\x01" "Modchip"},
};
static int head_has_menu_slots(void) { return head_at_least(28u); }
static void wr16(uint32_t a, unsigned v) { wr8(a, (uint8_t)(v >> 8)); wr8(a + 1u, (uint8_t)v); }
static int slot_item(unsigned i)
{
    unsigned k;
    if (rd8(MENU_LIST + 3u * i) != 1u) return -1;
    for (k = 0; k < sizeof menu_slots / sizeof menu_slots[0]; ++k)
        if (rd16(MENU_LIST + 3u * i + 1u) == menu_slots[k].screen) return (int)k;
    return -1;
}
/* An older head has no slot labels: drop our items from the end of the
 * working list (count BF26, last index BF22, cursor BF1E, first visible BF20). */
static void menu_slots_hide(unsigned per)
{
    unsigned count = rd16(0xbf26u), was = count;
    while (count > 1u && count <= 100u && slot_item(count - 1u) >= 0) --count;
    if (count == was) return;
    wr16(0xbf26u, count);
    wr16(0xbf22u, count - 1u);
    if (rd16(0xbf1eu) > count - 1u) wr16(0xbf1eu, count - 1u);
    if (rd16(0xbf20u) > count - 1u && per) wr16(0xbf20u, (count - 1u) / per * per);
}
static void menu_slots_label(unsigned count, unsigned top, unsigned per)
{
    unsigned i, k;
    for (k = 0; k < MENU_SLOT_COUNT; ++k)
        for (i = 0; i < MENU_SLOT_BYTES; ++i)
            wr8(0xc94u + MENU_SLOT_OFFSET + k * MENU_SLOT_BYTES + i,
                k < sizeof menu_slots / sizeof menu_slots[0] ? (uint8_t)menu_slots[k].text[i] : 0u);
    for (i = top; i < count && i < top + per; ++i) {
        int s = slot_item(i);
        uint32_t cell = MENU_CELLS + 4u * (i - top);
        if (s >= 0 && rd8(cell) == 1u && rd8(cell + 1u) == (uint8_t)(menu_slots[s].screen - 1u) && rd8(cell + 2u) == 0u)
            wr8(cell + 1u, menu_slots[s].row);
    }
    side_dirty();
}
#endif
uint32_t aprs_menu_page(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    uint32_t r;
    unsigned count, top, per, i;
#ifdef COMPANION
    if (!head_has_menu_slots()) menu_slots_hide(rd16(0xbf24u));
#endif
    r = STOCK_MENU_PAGE(a, b, c, d);
    count = rd16(0xbf26u); top = rd16(0xbf20u); per = rd16(0xbf24u);
#ifdef COMPANION
    if (head_has_menu_slots() && per <= 8u && count <= 100u) menu_slots_label(count, top, per);
#endif
    if (!head_has_menu_label() || per > 8u || count > 100u) return r;
    for (i = 0; i < count; ++i)
        if (rd8(MENU_LIST + 3u * i) == 1u && rd16(MENU_LIST + 3u * i + 1u) == MENU_ITEM_SCREEN) break;
    if (i < count && i >= top && i < top + per) {
        uint32_t cell = MENU_CELLS + 4u * (i - top);
        if (rd8(cell) == 1u && rd8(cell + 1u) == MENU_ITEM_SCREEN - 1u && rd8(cell + 2u) == 0u)
            wr8(cell + 1u, APRS_MENU_ROW);
    }
    return r;
}
