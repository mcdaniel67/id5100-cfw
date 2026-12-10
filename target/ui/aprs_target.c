/* MAIN-only UI binding. Stock remains the driver for keys and navigation. */
#include "aprs_target.h"
#include "../platform/module_ui.h"
#include "../service/runner.h"
#include "../settings/runtime.h"
#include "aprs_editor.h"
#include "aprs_head_title.h"
#include "panel_layout.h"
#include "../aprs_gps.h"
#include "../modules/aprsrx/afsk.h"
#include "aprs_view.h"
#include <stddef.h>
void aprs_home_badge(char band);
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
#endif
static uint16_t rd16(uint32_t a) { return (uint16_t)((unsigned)rd8(a) << 8 | rd8(a+1)); }
static uint32_t rd32(uint32_t a) { return (uint32_t)rd16(a) << 16 | rd16(a+2); }
static int our_page(void) { return rd16(0x13983u) == 0x56u; }
#ifdef APRS_HEAD_PANEL
static const uint8_t aprs_panel_kinds[] = {
    [EDITOR_STATUS] = PANEL_DASHBOARD, [EDITOR_ACTIONS] = PANEL_LIST,
    [EDITOR_SETTINGS] = PANEL_LIST, [EDITOR_VALUE] = PANEL_EDITOR,
    [EDITOR_HEARD] = PANEL_LIST, [EDITOR_HEARD_DETAIL] = PANEL_DETAIL,
    [EDITOR_DETAILS] = PANEL_DETAIL
};
static const uint8_t aprs_panel_actions[] = {
    [EDITOR_STATUS] = PANEL_MENU, [EDITOR_ACTIONS] = PANEL_SELECT,
    [EDITOR_SETTINGS] = PANEL_SELECT, [EDITOR_VALUE] = PANEL_APPLY,
    [EDITOR_HEARD] = PANEL_SELECT, [EDITOR_HEARD_DETAIL] = PANEL_NO_ACTION,
    [EDITOR_DETAILS] = PANEL_NO_ACTION
};

static int head_has_confirm(void)
{
    /* Startup identity supplied by the head over the controller link. */
    return rd32(0x12038u) == 0x31323530u && rd16(0x1203cu) == 0x3030u;
}

static unsigned displayed_panel_action(void)
{
    uint8_t header[8];
    for (unsigned i = 0; i < sizeof header; ++i) header[i] = rd8(0xd1cu + i);
    return ui_panel_action(header);
}
#endif
static void init(void)
{
    if (STATE->magic != APRS_UI_MAGIC) {
        uint8_t *p = (uint8_t *)STATE;
        unsigned i;
        for (i = 0; i < sizeof *STATE; ++i) p[i] = 0;
        HEARD->count = 0;
        HEARD->read_index = 0;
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
static int home_entry(void)
{
    static const char header[5] = {'F','-','3',' ',' '};
    unsigned i, screen = rd8(0xce9u);
    if (screen < 1 || screen > 4 || rd16(0x13983u) || rd8(0xacfcu) || rd8(0x139d7u)) return 0;
    for (i = 0; i < 5; ++i) if (rd8(0xe28u+i) != (uint8_t)header[i]) return 0;
    return 1;
}
static int details_visible(void)
{
    const char *button;
    unsigned i;
    if (!STATE->owned || STATE->suspended) return 0;
    if (rd16(0x13983u) != 0x56u || rd8(0xce9u) != 0x1du) return 0;
    if(EDITOR->page!=EDITOR_STATUS) {
        static const char marker[]="APRS MENU / BACK: STATUS";
        for(i=0;i<sizeof marker-1;++i)
            if(rd8(0xd1cu+PAGE_HDR+PAGE_COLS+i)!=(uint8_t)marker[i]) return 0;
        return 1;
    }
    for (i = 0; i < PAGE_COLS; ++i)
        if (rd8(0xd1cu + PAGE_HDR + PAGE_COLS + i) != ' ') return 0;
    if (STATE->displayed_command != 'A' && STATE->displayed_command != 'D') return 0;
    button = STATE->displayed_command == 'A' ? "QUICK: ARM TX" : "QUICK: DISARM TX";
    for (i = 0; button[i]; ++i)
        if (rd8(0xd1cu + PAGE_HDR + PAGE_COLS*6u + i) != (uint8_t)button[i]) break;
    if (!button[i]) return 1;
    if (STATE->displayed_command != 'A') return 0;
    /* A latched fault shows the same ARM command under its clearing label. */
    button = "QUICK: CLEAR FAULT + ARM";
    for (i = 0; button[i]; ++i)
        if (rd8(0xd1cu + PAGE_HDR + PAGE_COLS*6u + i) != (uint8_t)button[i]) return 0;
    return 1;
}
static void leave(const struct aprs_control_context *ctx)
{
    STATE->owned = 0; STATE->suspended = 0; STATE->open_depth = 0;
    STATE->displayed_command = 0;
    STATE->module_press_claimed = 0;
    aprs_editor_init(EDITOR);
    (void)aprs_controls_step(&STATE->controls, UI_LEAVE, ctx);
}
static unsigned quiescent(void)
{
    return !rd32(BEACON_STATUS_ADDR+offsetof(struct beacon_status,armed)) &&
        rd8(BEACON_STATUS_ADDR+offsetof(struct beacon_status,phase))==BEACON_PHASE_IDLE &&
        !rd8(BEACON_STATUS_ADDR+offsetof(struct beacon_status,fault)) && !rd8(0x1b707u) &&
        !(rd16(BEACON_STATUS_ADDR+offsetof(struct beacon_status,flags))&BEACON_MANUAL) &&
        !(rd8(0x12422u)&0x80u) && !rd8(0x11fddu);
}
static void editor_action(unsigned action)
{
    struct aprs_settings *settings=aprs_settings_state();
    uint32_t now=rd32(BEACON_STATUS_ADDR+offsetof(struct beacon_status_timed,now_ms));
    uint32_t last=rd32(BEACON_STATUS_ADDR+offsetof(struct beacon_status_timed,last_tx_ms));
    if(action==EDITOR_SEND) {
        if(aprs_settings_busy()) aprs_editor_notice(EDITOR,"Saving: wait");
        else if(rd8(BEACON_STATUS_ADDR+offsetof(struct beacon_status,phase))!=BEACON_PHASE_IDLE)
            aprs_editor_notice(EDITOR,"TX busy / fault");
        else if(rd16(BEACON_STATUS_ADDR+offsetof(struct beacon_status,frames)) && (uint32_t)(now-last)<30000u)
            aprs_editor_notice(EDITOR,"Wait 30s after last TX");
        else {wr8(0x1c3f8u,'N');++STATE->commands;EDITOR->page=EDITOR_STATUS;}
    } else if(action==EDITOR_ARM || action==EDITOR_DISARM) {
        if(aprs_settings_busy()) aprs_editor_notice(EDITOR,"Saving: wait");
        else {wr8(0x1c3f8u,action==EDITOR_ARM?'A':'D');++STATE->commands;EDITOR->page=EDITOR_STATUS;}
    } else if(action==EDITOR_REVERT) { settings->draft=settings->active;
    } else if(action==EDITOR_APPLY || action==EDITOR_SAVE) {
        int ok;
        if(!quiescent()){aprs_editor_notice(EDITOR,"Disarm TX before applying");return;}
        if(!aprs_preferences_valid(&settings->draft)){aprs_editor_notice(EDITOR,"Invalid station settings");return;}
        ok=action==EDITOR_SAVE?aprs_settings_save(1):aprs_settings_apply(1);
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

uint32_t aprs_ui_action(uint32_t event)
{
    /* The stock mapper resolves F4 through the current mode-filtered slot
     * table before we consider claiming a blank. All other actions pass on. */
    uint32_t action = STOCK_MAP(event);
    struct aprs_control_context ctx;
    struct aprs_control_result out;
    uint8_t cls = rd8(0x12002u), code = rd8(0x12003u), detail = rd8(0x12004u);
    unsigned live_match = rd8(0x12046u) == cls && rd8(0x12047u) == code && rd8(0x12048u) == detail;
    unsigned arrow;
    init();
    arrow = (code == 6u || code == 7u) &&
        EDITOR->page >= EDITOR_ACTIONS && EDITOR->page <= EDITOR_HEARD;
    ctx.home_entry_allowed = (uint8_t)(live_match && !action && (cls == 3 || (cls >= 1 && cls <= 4 && rd8(0xce9u) == cls)) && code == 0x17 && !detail && home_entry());
    ctx.details_visible = (uint8_t)details_visible();
    ctx.service_ready = (uint8_t)service_ready();
    if (event == 0x21u && ctx.home_entry_allowed) {
        out = aprs_controls_step(&STATE->controls, UI_OPEN, &ctx);
        if (out.navigation == UI_SHOW) STATE->pending_open = 1;
        return action; /* stock's blank action is already zero */
    }
#if defined(INTEGRATED_BUILD) || defined(APRS_UI_HOST_TEST)
    {
        const struct ram_ui_module *module = owned_module();
        if (module) {
            unsigned key = module_key(code);
#ifdef APRS_HEAD_PANEL
            if (code == PANEL_CONFIRM_KEY && head_has_confirm() && displayed_panel_action() == PANEL_SELECT)
                key = MODULE_UI_SELECT;
#endif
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
#ifdef APRS_HEAD_PANEL
    if (code == PANEL_CONFIRM_KEY && STATE->owned && !STATE->suspended && our_page() &&
        rd8(0x139d7u) == STATE->open_depth && head_has_confirm() &&
        EDITOR->page < sizeof aprs_panel_actions) {
        unsigned displayed = displayed_panel_action();
        if (displayed && displayed == aprs_panel_actions[EDITOR->page])
            code = displayed == PANEL_SELECT ? 4u : 1u;
    }
#endif
    if(STATE->owned && !STATE->suspended && our_page() && rd8(0xce9u)==0x1du &&
       live_match && cls==0x1du && !detail &&
       (arrow || code==1u || (EDITOR->page!=EDITOR_STATUS && (code==4u || code==8u))) &&
       (event==0x21u || event==0x22u)) {
        if(event==0x21u && ctx.details_visible && ctx.service_ready && !STATE->controls.pressed) {
            STATE->controls.pressed=1;
            if(!aprs_settings_busy()) {
                struct aprs_settings *settings=aprs_settings_state();
                unsigned action;
                if(arrow){
                    int delta = code == 6u ? -1 : 1;
                    if(EDITOR->page==EDITOR_VALUE)delta=-delta;
                    aprs_editor_dial(EDITOR,1,delta,&settings->draft);
                    return 0;
                }
                if(EDITOR->page==EDITOR_STATUS) settings->draft=settings->active;
                action=aprs_editor_key(EDITOR,code==1?EDITOR_MENU:code==8?EDITOR_BACK:EDITOR_QUICK,&settings->draft);
                if(EDITOR->page==EDITOR_HEARD_DETAIL && code==4u &&
                   EDITOR->selected<HEARD->count)
                    HEARD->detail=HEARD->entries[EDITOR->selected];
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
        ++STATE->suppressed;
        if (event == 0x21u && ctx.details_visible) {
            /* Act on the displayed command, not a fresh toggle: a concurrent
             * host disarm must never turn a visible DISARM press into ARM. */
            out = aprs_controls_step(&STATE->controls,
                STATE->displayed_command == 'D' ? UI_DISARM : UI_ARM, &ctx);
            if (out.command) { wr8(0x1c3f8u, out.command); ++STATE->commands; }
        }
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
            if(rd16(address)==size && rd16(address+2u)==(uint16_t)read)
                aprs_heard_add(HEARD,frame,size,heard_now());
        }
        ++read;
    }
    HEARD->read_index=write;
    EDITOR->heard_count=(uint8_t)HEARD->count;
}

void aprs_ui_tick(void)
{
    const struct aprs_control_context ctx = {0, 0, 0};
    unsigned depth = rd8(0x139d7u);
    init();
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
    if (STATE->pending_open) {
        STATE->pending_open = 0;
        if (home_entry() && service_ready()) {
            STATE->owned = 1;
            STATE->suspended = 0;
            STOCK_PUSH(0x56, 0);
            if (our_page()) {
                STATE->open_depth = rd8(0x139d7u);
                ++STATE->opens;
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
               EDITOR->page!=EDITOR_STATUS && !aprs_settings_busy())
                aprs_editor_dial(EDITOR,i,delta,&aprs_settings_state()->draft);
            EDITOR->last_dial[i]=d[i];
        }
        EDITOR->dial_valid=1;
    }
    if (!STATE->owned) {
        char mark = ' ';
        if (service_ready()) {
            unsigned flags = rd16(BEACON_STATUS_ADDR + offsetof(struct beacon_status, flags));
            unsigned wait = rd16(BEACON_STATUS_ADDR + offsetof(struct beacon_status, reserved));
            if (rd32(BEACON_STATUS_ADDR + offsetof(struct beacon_status, armed)))
                mark = aprs_settings_active()->band ? 'B' : 'A';
            /* A due beacon held by radio setup (TX band or frequency) needs the
             * operator; show it from home instead of only inside the page. */
            if ((mark != ' ' || (flags & BEACON_MANUAL)) && (flags & BEACON_PENDING) &&
                (wait == WAIT_BAND || wait == WAIT_FREQUENCY))
                mark = '!';
        }
        aprs_home_badge(mark);
    }
}
/* Monitor: status, position and the newest stations on the default page. */
static void monitor_rows(uint8_t *buf)
{
    static const unsigned rows[APRS_VIEW_ROWS] = {0, 2, 3, 4, 5};
    struct aprs_view_input in;
    struct aprs_view_station stations[APRS_VIEW_STATIONS];
    struct aprs_view view;
    struct aprs_input fix;
    struct aprs_coordinate from;
    unsigned have_fix, n, r, c;
    uint32_t now = heard_now();
    aprs_dashboard_input(&in);
    in.tx_band = aprs_settings_active()->band ? 'B' : 'A';
    n = HEARD->count < APRS_VIEW_STATIONS ? HEARD->count : APRS_VIEW_STATIONS;
    for (have_fix = 0, r = 0; r < n; ++r) have_fix |= HEARD->entries[r].has_position;
    /* One coherent live fix per paint, and only when a row can use it. */
    have_fix = have_fix && aprs_gps_snapshot(&fix, rd8);
    if (have_fix) aprs_geo_from_fix(&fix, &from);
    for (r = 0; r < n; ++r) {
        const struct aprs_heard_entry *e = &HEARD->entries[r];
        struct aprs_view_station *s = &stations[r];
        for (c = 0; c < APRS_VIEW_CALL; ++c) s->call[c] = c + 1u < APRS_VIEW_CALL ? e->call[c] : 0;
        s->age_s = (now - e->time_ms) / 1000u;
        s->has_range = 0;
        s->range_tenths_km = s->bearing_deg = 0;
        if (e->has_position && have_fix) {
            unsigned range, bearing;
            aprs_geo_range(&from, &e->position, &range, &bearing);
            s->range_tenths_km = (uint16_t)(range > 65535u ? 65535u : range);
            s->bearing_deg = (uint16_t)bearing;
            s->has_range = 1;
        }
    }
    aprs_view_monitor(&in, stations, n, &view);
    for (r = 0; r < APRS_VIEW_ROWS; ++r)
        for (c = 0; c < PAGE_COLS; ++c)
            buf[PAGE_HDR + rows[r] * PAGE_COLS + c] = (uint8_t)view.rows[r][c];
}
void aprs_ui_page(uint8_t *buf)
{
    const char *action;
    uint8_t command;
    unsigned i;
#ifdef APRS_HEAD_TITLE
    /* The stock builder leaves bytes 6 and 7 alone. Remove a retained tag
     * before checking whether this screen instance belongs to APRS. */
    if (buf[6] == APRS_HEAD_TITLE_TAG_LO && buf[7] == APRS_HEAD_TITLE_TAG_HI) {
        if (ui_panel_kind(buf)) buf[5] = 0;
        buf[6] = buf[7] = 0;
    }
#endif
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
#ifdef APRS_HEAD_PANEL
            if (head_has_confirm() && ui_panel_kind(buf) && ui_panel_kind(buf) != PANEL_DETAIL)
                buf[5] |= PANEL_SELECT;
#endif
            STATE->displayed_command = 0;
            return;
        }
    }
#endif
#ifdef APRS_HEAD_TITLE
    if (rd8(0x139d7u) == STATE->open_depth && buf[0] == 9 && buf[1] == 85 && buf[2] == 0) {
#ifdef APRS_HEAD_PANEL
        if (EDITOR->page < sizeof aprs_panel_kinds) {
            ui_panel_mark(buf, aprs_panel_kinds[EDITOR->page]);
            if (head_has_confirm() && !aprs_settings_busy() &&
                (EDITOR->page != EDITOR_HEARD || HEARD->count))
                buf[5] |= aprs_panel_actions[EDITOR->page];
        }
#else
        buf[6] = APRS_HEAD_TITLE_TAG_LO;
        buf[7] = APRS_HEAD_TITLE_TAG_HI;
#endif
    }
#endif
    if(EDITOR->page==EDITOR_HEARD || EDITOR->page==EDITOR_HEARD_DETAIL){
        struct aprs_input fix;
        struct aprs_coordinate from;
        const struct aprs_coordinate *position=NULL;
        if(EDITOR->page==EDITOR_HEARD_DETAIL && HEARD->detail.has_position &&
           aprs_gps_snapshot(&fix,rd8)){
            aprs_geo_from_fix(&fix,&from);
            position=&from;
        }
        aprs_heard_render(EDITOR,HEARD,heard_now(),position,buf);
        STATE->displayed_command=0;
        return;
    }
    if(EDITOR->page==EDITOR_DETAILS){
        /* Rows 0,2..5 stay the dashboard's counters; only the binding rows change. */
        static const char marker[]="APRS MENU / BACK: STATUS", help[]="BACK: MENU";
        for(i=0;i<PAGE_COLS;++i){
            buf[PAGE_HDR+PAGE_COLS+i]=i<sizeof marker-1?(uint8_t)marker[i]:' ';
            buf[PAGE_HDR+PAGE_COLS*6u+i]=i<sizeof help-1?(uint8_t)help[i]:' ';
        }
        STATE->displayed_command=0;
        return;
    }
    if(EDITOR->page!=EDITOR_STATUS) {
        struct aprs_settings *settings=aprs_settings_state();
        if(settings->status==SETTINGS_FAILED) aprs_editor_notice(EDITOR,"Save failed: old kept");
        else if(settings->status==SETTINGS_SAVED && EDITOR->notice[0]=='S') aprs_editor_notice(EDITOR,"Settings saved");
        else if(settings->status==SETTINGS_RAM && EDITOR->notice[0]=='S') aprs_editor_notice(EDITOR,"RAM only: resets at boot");
        aprs_editor_render(EDITOR,&settings->draft,
            rd32(BEACON_STATUS_ADDR+offsetof(struct beacon_status,armed))?1u:
                (rd16(BEACON_STATUS_ADDR+offsetof(struct beacon_status,flags))&BEACON_MANUAL)?2u:
                rd8(BEACON_STATUS_ADDR+offsetof(struct beacon_status,phase))==BEACON_PHASE_FAULT?3u:0u,
            settings->status | (aprs_preferences_equal(&settings->draft,&settings->active)?0u:0x80u),buf);
        STATE->displayed_command=0;
        return;
    }
    monitor_rows(buf);
    command = (rd32(BEACON_STATUS_ADDR + offsetof(struct beacon_status, armed)) ||
        (rd16(BEACON_STATUS_ADDR+offsetof(struct beacon_status,flags))&BEACON_MANUAL)) ? 'D' : 'A';
    action = command == 'D' ? "QUICK: DISARM TX" :
        rd8(BEACON_STATUS_ADDR + offsetof(struct beacon_status, phase)) == BEACON_PHASE_FAULT ?
        "QUICK: CLEAR FAULT + ARM" : "QUICK: ARM TX";
    if(aprs_settings_busy()) { command=0;action="Saving settings: wait"; }
    for (i = 0; i < PAGE_COLS; ++i) {
        buf[PAGE_HDR + PAGE_COLS + i] = ' ';
        buf[PAGE_HDR + PAGE_COLS*6u + i] = ' ';
    }
    for (i = 0; action[i] && i < PAGE_COLS; ++i)
        buf[PAGE_HDR + PAGE_COLS*6u + i] = (uint8_t)action[i];
    STATE->displayed_command = command;
}
