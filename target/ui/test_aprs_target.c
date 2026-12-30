#define _GNU_SOURCE
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "aprs_target.c"
#include "test_stock_model.h"
uint8_t aprs_ui_test_ram[0x20000] __attribute__((aligned(4)));
static struct test_stock_model stock_model = { .dashboard_override = 1 };
#define mapped stock_model.mapped
#define maps stock_model.maps
#define pushes stock_model.pushes
#define pops stock_model.pops
#define push_fails stock_model.push_fails
#define menu_builds stock_model.menu_builds
#define dashboard_in stock_model.dashboard
#define tune_calls stock_model.tune_calls
#define hold_feedback stock_model.hold_feedback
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
uint32_t aprs_ui_test_menu_page(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    return test_stock_menu_page(&stock_model, aprs_ui_test_ram, a, b, c, d);
}
void aprs_ui_test_pop(void) { test_stock_pop(&stock_model, aprs_ui_test_ram); }
static char badge_mark;
uint8_t aprs_test_home_keys[5];
void aprs_home_badge_at(char band, unsigned key) { (void)key; badge_mark = band; }
/* The binding test supplies its own model input so Monitor composition can
 * be checked here; the shared model applies it through dashboard_override. */
void aprs_dashboard_input(struct aprs_view_input *in)
{
    test_stock_dashboard_input(&stock_model, aprs_ui_test_ram, in);
}
uint32_t aprs_ui_test_map(uint32_t event) { return test_stock_map(&stock_model, event); }
void aprs_ui_test_push(uint16_t id, uint16_t state)
{
    test_stock_push(&stock_model, aprs_ui_test_ram, id, state);
}
static void w32(unsigned a, uint32_t n)
{
    for (unsigned i = 0; i < 4; ++i) aprs_ui_test_ram[a+i] = (uint8_t)(n >> (24-i*8));
}
#define A_RX channel_rx(0)
#define A_WORK channel_work(0)
static int dial_steps[2];
int aprs_test_dial_take(unsigned b)
{
    int delta=dial_steps[b];
    dial_steps[b]=0;
    return delta;
}
static void confirm_band(unsigned b,unsigned hz)
{
    test_stock_confirm_band(aprs_ui_test_ram,b,hz);
}
static void confirm_a(unsigned hz) { confirm_band(0,hz); }
void aprs_test_tune_band(unsigned b,uint32_t hz)
{
    test_stock_tune_band(&stock_model, aprs_ui_test_ram, b, hz);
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
    memset(aprs_ui_test_ram + 0xe2d, ' ', 25);
    memset(aprs_test_home_keys, 0, sizeof aprs_test_home_keys);
    aprs_ui_test_ram[0x1397b]=0x80;
    tune_calls=hold_feedback=aprs_channel=0;
    w32(A_WORK,144390000); confirm_a(144390000);
    aprs_settings_init();
    {
        struct aprs_settings *s=aprs_settings_state();
        memcpy(s->active.packet.source.call,"N7TST",6); s->active.packet.source.ssid=7;
        s->draft=s->active;
    }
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
static void press(unsigned code)
{
    key(0x1d,code);
    assert(!aprs_ui_action(0x21));
    release();
}

static void preview_drive(const char *name);
static void test_radar_channels(void)
{
    uint8_t *page = aprs_ui_test_ram + 0xd1c;
    const unsigned armed = BEACON_STATUS_ADDR + offsetof(struct beacon_status, armed);
    int x,y;
    aprs_geo_offset(90,49,&x,&y); assert(x==49 && !y);
    aprs_geo_offset(180,49,&x,&y); assert(!x && y==49);
    assert(aprs_tuned(1,144349800) && !aprs_tuned(1,144349799));
    assert(aprs_tuned(2,440800200) && !aprs_tuned(2,440800201));
    assert(!aprs_tuned(3,144390000));
    reset(); open_view();
    memcpy(aprs_ui_test_ram+0x12038,"127000",6);
    page[0]=9; page[1]=85;
    press(1);
    EDITOR->selected=FIELD_RADAR;
    aprs_ui_page(page); press(4); aprs_ui_page(page);
    w32(A_RX,0); aprs_ui_page(page);
    assert(EDITOR->page==EDITOR_RADAR && page_row(2,"A off channel"));
    w32(0x670,144390000); aprs_ui_page(page);
    assert(page_row(2,"Waiting for GPS"));
    aprs_ui_test_ram[0x13909]=1;
    aprs_ui_test_ram[0x14d00]=0x20;
    memcpy(aprs_ui_test_ram+0x14d0f,"45300000N120300000W",19);
    aprs_ui_page(page); assert(page_row(2,"Waiting for RX"));
    HEARD->count=1;
    strcpy(HEARD->entries[0].call,"K7TEST");
    HEARD->entries[0].position.latitude=45*60000+30000+18000;
    HEARD->entries[0].position.longitude=-(120*60000+30000);
    HEARD->entries[0].has_position=1;
    aprs_ui_page(page);
    assert(EDITOR->zoom==3 && EDITOR->visible==1);
    preview_drive("radar-fit");
    --aprs_ui_test_ram[0x12049]; aprs_ui_tick(); aprs_ui_page(page);
    preview_drive("radar-range");
    assert(!EDITOR->visible && page_row(2,"Outside range") && page_row(4,"      "));
    --aprs_ui_test_ram[0x12049]; aprs_ui_tick();
    HEARD->count=APRS_HEARD_CAPACITY;
    for (unsigned i=0;i<HEARD->count;++i) {
        struct aprs_heard_entry *e=&HEARD->entries[i];
        strcpy(e->call,"K7ABC");
        e->position.latitude=45*60000+30000+100*i;
        e->position.longitude=-(120*60000+30000);
        e->has_position=1;
    }
    aprs_ui_page(page);
    assert(EDITOR->visible==12 && EDITOR->radar_valid && page_row(2,"K7ABC"));
    HEARD->entries[0].motion=42;
    aprs_ui_page(page);
    assert(EDITOR->radar_valid && ADL_RECORD[0]=='A');
    HEARD->entries[0].motion=0;
    assert(ADL_RECORD[0]=='A' && adl_crc(ADL_RECORD,ADL_RECORD[5])==(ADL_RECORD[6]|ADL_RECORD[7]<<8));
    HEARD->entries[1].repeated=1;
    ++aprs_ui_test_ram[0x12049]; ++aprs_ui_test_ram[0x1204a];
    aprs_ui_tick(); aprs_ui_page(page);
    assert(page_row(0,"RADAR   25 km") && page_row(4,"Via digi"));
    press(4); assert(EDITOR->page==EDITOR_HEARD_DETAIL);
    press(8); assert(EDITOR->page==EDITOR_RADAR);
    w32(BEACON_STATUS_ADDR+offsetof(struct beacon_status_timed,now_ms),1800000);
    aprs_ui_page(page);
    assert(!EDITOR->radar_valid && page_row(2,"No recent positions"));
    press(8); EDITOR->selected=FIELD_CHANNEL;
    aprs_ui_page(page); press(4); press(7);
    assert(EDITOR->page==EDITOR_CHANNEL && EDITOR->channel==1);
    memcpy(aprs_ui_test_ram+0x12038,"132000",6);
    aprs_ui_page(page); assert(ui_panel_action(page)==PANEL_SELECT && page_row(4,"Preview for A"));
    press(7); press(PANEL_CONFIRM_KEY); /* stale touch after browsing */
    assert(!tune.wanted && !aprs_channel);
    press(6); aprs_ui_page(page);
    w32(armed,1); press(PANEL_CONFIRM_KEY); press(4);
    assert(!aprs_channel && !tune.wanted && channel_ready());
    aprs_ui_page(page); assert(!ui_panel_action(page));
    w32(armed,0); aprs_ui_tick(); assert(!aprs_channel && channel_ready());
    aprs_settings_state()->status = SETTINGS_FAILED;
    aprs_ui_page(page); aprs_ui_page(page);
    assert(page_row(0,"APRS 2 ") && ui_panel_action(page)==PANEL_SELECT);
    aprs_settings_state()->status = SETTINGS_DEFAULTS;
    tune.pending=1;
    editor_action(EDITOR_SET_CHANNEL);
    assert(!tune.wanted && !aprs_channel);
    tune.pending=0;
    press(PANEL_CONFIRM_KEY); aprs_ui_tick(); assert(aprs_channel==1 && !HEARD->count);
    aprs_ui_page(page); assert(!ui_panel_action(page) && page_row(4,"Current on A"));
    editor_action(EDITOR_ARM); editor_action(EDITOR_SEND);
    assert(!aprs_ui_test_ram[0x1c3f8]);
    press(7); press(4); aprs_ui_tick(); assert(aprs_channel==2);
    for (unsigned c=3; c<APRS_CHANNELS; ++c) {
        press(7); press(4); aprs_ui_tick();
        assert(aprs_channel==c && !tx_channel());
        editor_action(EDITOR_ARM); editor_action(EDITOR_SEND); assert(!aprs_ui_test_ram[0x1c3f8]);
    }
    press(7); press(4); aprs_ui_tick(); assert(!aprs_channel);
}

static void preview_home(const char *name)
{
    uint8_t block[0x444]={0};
    const char *dir=getenv("ID5100_PREVIEW");
    char path[512];
    assert(ADL_RECORD[0]=='A' && adl_crc(ADL_RECORD,ADL_RECORD[5])==(ADL_RECORD[6]|ADL_RECORD[7]<<8));
    if (!dir) return;
    block[5]=2; block[0x55]=rd8(0xce9); block[0x68]=0x40; block[0x440]=1;
    memcpy(block+ADL_OFFSET,ADL_RECORD,256);
    assert(snprintf(path,sizeof path,"%s/home-%s.blk",dir,name)<(int)sizeof path);
    FILE *out=fopen(path,"wb");
    assert(out && fwrite(block,1,sizeof block,out)==sizeof block && !fclose(out));
}
static void native_press(unsigned b)
{
    aprs_ui_test_ram[0x1397b]=0x8b | (b<<6);
    aprs_ui_test_ram[0xce9]=3+b;
    mapped=0;
    key(3+b,0x17);
    assert(!aprs_ui_action(0x21));
    aprs_ui_tick();
    assert(!aprs_ui_action(0x22));
    release();
    assert(!STATE->owned && !STATE->pending_open);
}
static void test_last_heard_back(void)
{
    /* The stock screen stack can pop before the display block has been
     * rebuilt. Exercise both a stale panel and a cleared Home header. */
    for (unsigned b=0;b<2;++b) {
        unsigned original=b?441700000:146520000;
        reset();
        memcpy(aprs_ui_test_ram+0x12038,"127000",6);
        aprs_ui_test_ram[0xcfc]=0x40;
        w32(channel_work(b),original);
        confirm_band(b,original);
        native_press(b);
        dial_steps[b]=1;
        aprs_ui_tick(); aprs_ui_tick();
        assert(aprs_channel==1 && channel_ready());
        for (unsigned pass=0;pass<2;++pass) {
            key(3+b,pass?0x1f:0x0d);
            assert(!aprs_ui_action(0x21));
            aprs_ui_tick(); release();
            assert(STATE->owned && EDITOR->page==EDITOR_STATUS && !tune.legacy);
            aprs_ui_test_ram[0xcfc]=0;
            aprs_ui_tick();
            assert(aprs_owner==b);
            screen(0,0);
            if (pass) aprs_ui_test_ram[0xce9]=3+b;
            release();
            assert(!STATE->owned && aprs_owner==b && !tune.restoring);
            aprs_ui_test_ram[0xce9]=3+b;
            aprs_ui_test_ram[0xcfc]=0x40;
            aprs_ui_tick();
            assert(side_state.shown && side_state.side==b && aprs_dial_owner==b);
            assert(aprs_channel==1 && rd32(channel_work(b))==144350000 && tune_calls==2);
        }
        dial_steps[b]=1; aprs_ui_tick(); aprs_ui_tick();
        assert(aprs_channel==2 && rd32(channel_work(b))==440800000);
        native_press(b);
        assert(!tune.active && rd32(channel_work(b))==original);
    }
}
static void test_native(void)
{
    const uint8_t records[2][16]={
        {0x1a,0x46,0x13,0, 0,0x4c,0x4b,0x40, 0,0,8,14,0x40,0x20,0x80,0},
        {0x1a,0x53,0xce,0xa0, 0,0x4c,0x4b,0x40, 0,0,0,14,0x48,0x34,0x81,0}
    };
    for (unsigned b=0;b<2;++b) {
        dashboard_in.runner_valid=dashboard_in.rx_valid=dashboard_in.rx_state=1;
        unsigned other=1-b;
        reset();
        memcpy(aprs_ui_test_ram+0x12038,"127000",6);
        aprs_ui_test_ram[0xcfc]=0x40;
        for (unsigned i=0;i<2;++i) {
            memcpy(aprs_ui_test_ram+channel_work(i),records[i],16);
            aprs_ui_test_ram[0x13981+i]=i?0x27:0x2f;
            confirm_band(i,rd32(channel_work(i)));
        }
        assert(aprs_owner==APRS_NONE && aprs_dial_owner==APRS_NONE);
        native_press(b);
        assert(!pushes && side_state.shown && side_state.side==b);
        assert(tx_channel() && aprs_owner==b && aprs_dial_owner==b);
        assert(memmem(ADL_RECORD,ADL_SIZE,"APRS 1 144.390 1200",19));
        preview_home(b?"b":"a");
        assert(!rd32(channel_work(b)+4) && !(rd8(channel_work(b)+12)&12));
        assert(!memcmp(aprs_ui_test_ram+channel_work(other),records[other],16));
        w32(BEACON_STATUS_ADDR+offsetof(struct beacon_status,armed),1);
        aprs_ui_test_ram[0x1b705]=1;
        dial_steps[b]=-1; aprs_ui_tick();
        assert(aprs_owner==APRS_NONE && rd32(channel_work(b))==144390000 && !tx_channel());
        w32(BEACON_STATUS_ADDR+offsetof(struct beacon_status,armed),0);
        aprs_ui_tick(); assert(tune_calls==1);
        aprs_ui_test_ram[0x1b705]=0;
        aprs_ui_tick(); aprs_ui_tick();
#ifdef DMR_CAPTURE
        if (!b) {
            assert(aprs_owner==0 && aprs_dmr(aprs_channel) && !tx_channel());
            assert(tune.profile_flags==4 && rd32(channel_work(b))==440725000);
            assert(memmem(ADL_RECORD,ADL_SIZE,"APRS 6 440.725 DMR",18));
            dial_steps[b]=-1; aprs_ui_tick(); aprs_ui_tick();
        }
#endif
        assert(aprs_owner==b && aprs_channel==APRS_AIS_2 && !tx_channel() && rd32(channel_work(b))==162025000);
        assert(memmem(ADL_RECORD,ADL_SIZE,"APRS 5 162.025 AIS",18) && memmem(ADL_RECORD,ADL_SIZE,"AIS SHIPS 2",11));
        dial_steps[b]=-1; aprs_ui_tick(); aprs_ui_tick();
        assert(aprs_channel==APRS_AIS_1 && !tx_channel() && aprs_fast(aprs_channel) && rd32(channel_work(b))==161975000);
        dial_steps[b]=-1; aprs_ui_tick(); aprs_ui_tick();
        assert(aprs_owner==b && aprs_channel==2 && !tx_channel() && !aprs_ais(aprs_channel) && rd32(channel_work(b))==440800000);
        preview_home(b?"uhf-b":"uhf-a");
        dial_steps[b]=1; aprs_ui_tick(); aprs_ui_tick();
        dial_steps[b]=1; aprs_ui_tick(); aprs_ui_tick();
        dial_steps[b]=1; aprs_ui_tick(); aprs_ui_tick();
#ifdef DMR_CAPTURE
        if (!b) {
            assert(aprs_dmr(aprs_channel) && !tx_channel());
            dial_steps[b]=1; aprs_ui_tick(); aprs_ui_tick();
        }
#endif
        assert(tx_channel() && !aprs_channel);
        native_press(other);
        w32(BEACON_STATUS_ADDR+offsetof(struct beacon_status_timed,now_ms),4500);
        aprs_ui_tick();
        assert(aprs_owner==b && !tune.prompt);
        native_press(other);
        assert(tune.prompt && aprs_owner==b && side_state.warn);
        preview_home(b?"move-to-a":"move-to-b");
        native_press(other);
        aprs_ui_tick();
        assert(aprs_owner==other && tx_channel() && !memcmp(aprs_ui_test_ram+channel_work(b),records[b],16));
        native_press(other);
        assert(!tune.active && aprs_owner==APRS_NONE && !side_state.shown);
        assert(!memcmp(aprs_ui_test_ram+channel_work(other),records[other],16));
        native_press(b);
        w16(0x1233b+2*b,3); /* a different memory with same frequency wins */
        aprs_ui_tick();
        assert(!tune.active && !side_state.shown && rd32(channel_work(b))==144390000);
        aprs_ui_test_ram[channel_work(b)+9]=5;
        native_press(b);
        assert(!tune.active && aprs_owner==APRS_NONE && side_state.warn);
        w32(BEACON_STATUS_ADDR+offsetof(struct beacon_status_timed,now_ms),8000);
        aprs_ui_tick(); assert(!side_state.shown);
    }
}

/* Power-up with APRS mode remembered: comes back on its side and channel, disarmed, and leaving it
 * later goes to the frequency from before it. */
static void test_resume(void)
{
    static const uint8_t origin[APRS_ORIGIN_BYTES]={0x08,0xbb,0x42,0x90, 0,9,0x27,0xc0, 0x10,8,0x81}; /* 146.490, 600 kHz */
    for (unsigned b=0;b<2;++b) for (unsigned stock_kept=0;stock_kept<2;++stock_kept) for (unsigned c=0;c<APRS_CHANNELS;++c) {
        const uint32_t hz=aprs_profiles[c].hz, vfo=stock_kept?hz:146490000u;
        reset();
        memcpy(aprs_ui_test_ram+0x12038,"132000",6);
        for (unsigned i=0;i<2;++i) {
            const uint32_t w=channel_work(i);
            w32(w,i==b?vfo:443550000u); aprs_ui_test_ram[w+8]=0x10; aprs_ui_test_ram[w+14]=0x80;
            if (i==b && !stock_kept) { memcpy(aprs_ui_test_ram+w+4,origin+4,4); aprs_ui_test_ram[w+12]=8; aprs_ui_test_ram[w+14]=0x81; }
            aprs_ui_test_ram[0x13981+i]=0x27; confirm_band(i,rd32(w));
        }
        aprs_settings_state()->active.band=(uint8_t)APRS_RESUME_WORD(b,c);
        aprs_settings_state()->journal.record[APRS_RECORD_RESUME_HIGH]=(uint8_t)(APRS_RESUME_WORD(b,c)>>8);
        aprs_origin_encode(aprs_settings_state()->journal.record,origin);
        keep_reset(); aprs_ui_test_ram[0xcfc]=0x40;
        aprs_ui_test_ram[0xce9]=6; aprs_ui_tick();
#ifdef DMR_CAPTURE
        if (aprs_dmr(c)) assert(keep.booted); /* invalid resume rejected immediately */
        else
#endif
        assert(!tune.active && !tune_calls && !keep.booted);  /* not Home yet */
        aprs_ui_test_ram[0xce9]=3; aprs_ui_tick(); aprs_ui_tick();
#ifdef DMR_CAPTURE
        if (aprs_dmr(c)) {
            assert(!tune.active && !tune_calls && keep.booted);
            continue;
        }
#endif
        assert(tune.active && tune.band==b && aprs_owner==b && aprs_channel==c && rd32(channel_work(b))==hz && keep.booted);
        assert(rd32(channel_work(!b))==443550000u && !aprs_ui_test_ram[0x1c3f8] && !rd32(BEACON_STATUS_ADDR+offsetof(struct beacon_status,armed)));
        exit_channel(0); aprs_ui_tick(); aprs_ui_tick(); aprs_ui_tick();
        assert(!tune.active && rd32(channel_work(b))==146490000u && rd32(channel_work(b)+4)==600000u);
        assert((rd8(channel_work(b)+12)&12)==8 && rd8(channel_work(b)+14)==0x81);
    }
    reset(); memcpy(aprs_ui_test_ram+0x12038,"132000",6);                       /* gives up; and nothing saved, nothing done */
    aprs_settings_state()->active.band=APRS_PREF_RESUME; keep_reset();
    w32(BEACON_STATUS_ADDR+offsetof(struct beacon_status_timed,now_ms),RESUME_WAIT_MS); aprs_ui_tick(); assert(keep.booted && !tune.active);
    reset(); memcpy(aprs_ui_test_ram+0x12038,"132000",6); keep_reset(); aprs_ui_tick(); assert(keep.booted && !tune.active);
    /* A channel this build does not have (a smaller bank than before): stays off. */
    aprs_settings_state()->active.band=(uint8_t)APRS_RESUME_WORD(0,APRS_CHANNELS);
    aprs_settings_state()->journal.record[APRS_RECORD_RESUME_HIGH]=(uint8_t)(APRS_RESUME_WORD(0,APRS_CHANNELS)>>8);
    aprs_ui_test_ram[0xcfc]=0x40; keep_reset(); aprs_ui_tick(); assert(keep.booted && !tune.active && !aprs_channel);
}
static void test_channel_dial(void)
{
    uint8_t *page=aprs_ui_test_ram+0xd1c;
    reset(); open_view(); hold_feedback=1;
    ++aprs_ui_test_ram[0x12049]; aprs_ui_tick();
    assert(tune_calls==2 && rd32(A_WORK)==144350000 && !aprs_channel && tune.pending);
    aprs_ui_page(page);
    assert(!EDITOR->displayed_auto && !EDITOR->displayed_beacon);
    confirm_a(144350000); aprs_ui_tick();
    assert(aprs_channel==1 && !tune.pending);
    ++aprs_ui_test_ram[0x12049]; aprs_ui_tick();
    assert(rd32(A_WORK)==440800000 && aprs_channel==1);
    confirm_a(440800000); aprs_ui_tick(); assert(aprs_channel==2);
    page[0]=9; page[1]=85;
    memset(&dashboard_in,0,sizeof dashboard_in);
    dashboard_in.runner_valid=dashboard_in.rx_valid=1;
    preview_drive("channel-3");
    assert(page_row(0,"APRS 3 440.800 9600"));
    assert(buttons.beacon_state==ADL_BEACON_RX_ONLY && !EDITOR->displayed_auto && !EDITOR->displayed_beacon);
    screen(0,0); release(); assert(rd32(A_WORK)==144390000);
    confirm_a(144390000); aprs_ui_tick(); assert(aprs_channel==2 && !tune.active);
    assert(!aprs_ui_test_ram[0x1c3f8]);
    reset(); open_view();
    --aprs_ui_test_ram[0x12049]; aprs_ui_tick(); aprs_ui_tick();
    assert(aprs_channel==APRS_CHANNELS-1);
#ifdef DMR_CAPTURE
    assert(aprs_dmr(aprs_channel) && tune.profile_flags==4 && !tx_channel());
    assert(rd32(A_WORK)==440725000 && !aprs_ui_test_ram[0x1c3f8]);
#endif
    ++aprs_ui_test_ram[0x12049]; aprs_ui_tick(); aprs_ui_tick();
    assert(!aprs_channel && tune.active);
    w32(BEACON_STATUS_ADDR+offsetof(struct beacon_status,armed),1);
    ++aprs_ui_test_ram[0x12049]; aprs_ui_tick();
    assert(!aprs_channel && tune_calls==3);
    reset(); open_view(); hold_feedback=1;
    ++aprs_ui_test_ram[0x12049]; aprs_ui_tick();
    ++aprs_ui_test_ram[0x12049]; aprs_ui_tick();
    assert(tune_calls==2 && tune.wanted==2);
    confirm_a(144350000); aprs_ui_tick();
    assert(tune_calls==3 && rd32(A_WORK)==440800000 && !aprs_channel);
    confirm_a(440800000); aprs_ui_tick(); assert(aprs_channel==2);
    screen(0x21,2); release();
    assert(STATE->suspended && rd32(A_WORK)==440800000);
    screen(0,0); release();
    confirm_a(144390000); aprs_ui_tick(); assert(!tune.active && aprs_channel==2);
    reset(); open_view(); hold_feedback=1;
    ++aprs_ui_test_ram[0x12049]; aprs_ui_tick();
    w32(BEACON_STATUS_ADDR+offsetof(struct beacon_status_timed,now_ms),1600);
    aprs_ui_tick(); aprs_ui_tick();
    assert(tune_calls==3 && !tune.active && !aprs_channel);
    reset(); open_view();
    ++aprs_ui_test_ram[0x12049]; aprs_ui_tick();
    w32(A_WORK,146520000); screen(0,0); release();
    assert(tune_calls==2 && rd32(A_WORK)==146520000 && !tune.active);
    reset(); w32(A_WORK,146520000); confirm_a(146520000); open_view();
    assert(rd32(A_WORK)==144390000 && tune.origin.hz==146520000);
    screen(0,0); release(); aprs_ui_tick();
    assert(rd32(A_WORK)==146520000 && !tune.active);
    reset(); aprs_ui_test_ram[A_WORK+9]=5; open_view();
    ++aprs_ui_test_ram[0x12049]; aprs_ui_tick(); assert(!tune_calls);
}

static unsigned ring_written;
static void ring_put(const uint8_t *frame, unsigned size);
static unsigned frame(uint8_t *out, const char *src, unsigned ssid, int digi);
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
    assert(page_row(0, "APRS 1 144.390") && page_row(2, "  No stations heard yet"));
    assert(page_row(6, "  A channel   B list") && details_visible());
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
    strcpy(HEARD->entries[1].call, "N7TST"); HEARD->entries[1].time_ms = 0;
    aprs_ui_page(page);
    assert(page_row(2, "  K7ABC-9   30s ") && page_row(3, "  N7TST     50s "));
    assert(page_row(4, "                          ")); /* no GPS: no invented range */
    aprs_settings_state()->active.band = 1;
    aprs_ui_page(page); assert(page_row(0, "APRS 1 144.390") && !strcmp(buttons.info[0], "TX A"));
    dashboard_in.pending = 1; dashboard_in.wait_reason = 2; aprs_ui_page(page);
    assert(page_row(0, "ARMED A  WAIT GPS")); dashboard_in.pending = 0;  /* waits take the title */
    /* The knob and arrows walk Auto, Beacon, then the stations. */
    aprs_ui_test_ram[0x1204a] = 2; aprs_ui_tick(); assert(EDITOR->selected == MAIN_STATIONS);
    aprs_ui_page(page); assert(page_row(2, "> K7ABC-9") && !buttons.focus);
    key(0x1d, 4); assert(!aprs_ui_action(0x21) && EDITOR->page == EDITOR_HEARD_DETAIL); release();
    aprs_ui_page(page); assert(page_row(0, "K7ABC-9") && !aprs_ui_test_ram[0x1c3f8]);
    key(0x1d, 8); assert(!aprs_ui_action(0x21) && EDITOR->page == EDITOR_STATUS && EDITOR->selected == MAIN_STATIONS);
    release();
    /* A new station keeps the highlight on the same entry. */
    memmove(&HEARD->entries[1], &HEARD->entries[0], 2 * sizeof HEARD->entries[0]); HEARD->count = 3;
    strcpy(HEARD->entries[0].call, "W7NEW"); aprs_ui_page(page);
    assert(EDITOR->selected == MAIN_STATIONS + 1 && page_row(3, "> K7ABC-9"));
    /* Traffic from the receiver updates the count first; the highlight still holds,
     * also when the highlighted station itself moves to the top. */
    {
        uint8_t f[AFSK_MAX_FRAME]; unsigned n = frame(f, "W7RING", 0, 0);
        ring_written = 0; HEARD->read_index = 0;
        ring_put(f, n); aprs_ui_tick(); aprs_ui_page(page);
        assert(EDITOR->selected == MAIN_STATIONS + 2 && page_row(4, "> K7ABC-9"));
        n = frame(f, "K7ABC", 9, 0); ring_put(f, n); aprs_ui_tick(); aprs_ui_page(page);
        assert(EDITOR->selected == MAIN_STATIONS && page_row(2, "> K7ABC-9"));
        /* A press between arrival and repaint opens the station that was drawn. */
        n = frame(f, "W7LATE", 0, 0); ring_put(f, n); aprs_ui_tick();
        key(0x1d, 4); assert(!aprs_ui_action(0x21) && !strcmp(HEARD->detail.call, "K7ABC-9")); release();
        key(0x1d, 8); assert(!aprs_ui_action(0x21)); release();
        aprs_ui_page(page);
    }
    /* Nearest first: positions sort by range, the rest follow newest first. */
    aprs_ui_test_ram[0x13909] = 1; aprs_ui_test_ram[0x14d00] = 0x20;
    memcpy(aprs_ui_test_ram + 0x14d0f, "45300000N120300000W", 19);
    HEARD->count = 4;
    for (unsigned i = 0; i < 4; ++i) {
        HEARD->entries[i].has_position = i != 1; HEARD->entries[i].object = 0;
        HEARD->entries[i].call[0] = (char)('A' + i); HEARD->entries[i].call[1] = 0;
        HEARD->entries[i].position.latitude = 45*60000+30000 + (int)(5-i)*6000;
        HEARD->entries[i].position.longitude = -(120*60000+30000);
    }
    EDITOR->selected = MAIN_STATIONS + 1; LIST->call[0] = 0;
    aprs_ui_page(page); assert(page_row(2, "  A") && page_row(3, "> B") && page_row(5, "  D"));
    editor_action(EDITOR_ORDER); aprs_ui_page(page);
    assert(page_row(2, "  D") && page_row(3, "  C") && page_row(4, "  A") && page_row(5, "> B"));
    ++aprs_ui_test_ram[0x1204a]; aprs_ui_tick(); --aprs_ui_test_ram[0x1204a]; aprs_ui_tick();
    EDITOR->selected = MAIN_STATIONS; key(0x1d, 4); /* moved since the paint: the row decides */
    assert(!aprs_ui_action(0x21) && !strcmp(HEARD->detail.call, "D")); release();
    key(0x1d, 8); assert(!aprs_ui_action(0x21)); release();
    aprs_ui_test_ram[0x14d00] = 0; aprs_ui_page(page); assert(page_row(2, "  A") || page_row(2, "> A"));
    editor_action(EDITOR_ORDER);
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
    screen(0, 0);
    /* Model the stock Home repaint over the Settings buffer. */
    aprs_ui_test_ram[0xce9] = 3;
    memcpy(aprs_ui_test_ram+0xe28, "F-3  ", 5);
    memset(aprs_ui_test_ram+0xe2d, ' ', 25);
    release(); assert(!STATE->owned);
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
/* Optional display blocks for tools/headsim/adl_drill.py. */
static void preview_drive(const char *name)
{
    uint8_t block[0x444]={0}, *page=aprs_ui_test_ram+0xd1c;
    const char *dir=getenv("ID5100_PREVIEW");
    char path[512];
    aprs_ui_page(page);
    assert(ADL_RECORD[0]=='A' && adl_crc(ADL_RECORD,ADL_RECORD[5])==(ADL_RECORD[6]|ADL_RECORD[7]<<8));
    if (!dir) return;
    block[5]=2; block[0x55]=0x1d; block[0x440]=1;
    memcpy(block+0x88,page,191);
    memcpy(block+ADL_OFFSET,ADL_RECORD,256);
    assert(snprintf(path,sizeof path,"%s/panel-%s.blk",dir,name)<(int)sizeof path);
    FILE *out=fopen(path,"wb");
    assert(out && fwrite(block,1,sizeof block,out)==sizeof block && !fclose(out));
}

static void test_radio_pages(void)
{
    const unsigned now=BEACON_STATUS_ADDR+offsetof(struct beacon_status_timed,now_ms);
    uint8_t *page=aprs_ui_test_ram+0xd1c,f[128];
    const char *wx="!4530.00N/12030.00W_220/012g021t048r012p120h87b10082";
    reset(); open_view();
    memcpy(aprs_ui_test_ram+0x12038,"127000",6);
    page[0]=9; page[1]=85;
    aprs_ui_test_ram[0x13909]=1;
    aprs_ui_test_ram[0x14d00]=0x20;
    memcpy(aprs_ui_test_ram+0x14d0f,"45300000N120300000W",19);
    dashboard_in.gps_valid=dashboard_in.runner_valid=1;
    w32(0x670,144390000); w32(0x690,146520000);
    w32(now,50); aprs_ui_test_ram[0x685]=128; test_rssi[0]=720;
    aprs_ui_tick();
    w32(now,18000);
    press(1);
    EDITOR->selected=FIELD_ACTIVITY; aprs_ui_page(page); press(4);
    assert(EDITOR->page==EDITOR_ACTIVITY);
    for (unsigned i=0;i<5;++i) {
        WATCH->slot[i].hz=144390000+12500*i;
        WATCH->slot[i].history=0x7559a>>(2*i);
    }
    preview_drive("activity"); press(4);
    assert(WATCH->slot[0].pinned);
    press(0x0a); assert(DRIVE->group==1 && !WATCH->slot[0].pinned);
    press(0x0a); press(0x0a);
    assert(DRIVE->group==0 && WATCH->slot[0].pinned);
#ifndef APRS_MEMORY_NAMES
    assert(!strcmp(memory_name(146520000),"TEST SIMPLEX") && !memory_name(111111111));
#endif
    for (unsigned i=0;i<8;++i) observe(441000000+25000*i,1,420,18000);
    assert(WATCH->slot[0].hz==144390000);
    press(8); EDITOR->selected=FIELD_WX; press(4);
    aprs_ui_page(page); assert(page_row(3,"report                    "));   /* no side named: APRS may be on B */
    ring_written=0;
    unsigned n=frame(f,"K7WX",1,1)-6;
    memcpy(f+n,wx,strlen(wx));
    ring_put(f,n+strlen(wx)); aprs_ui_tick();
    assert(traffic.wx[0].temp==48 && traffic.wx[0].pressure==10082);
    assert(traffic.wx[0].located && traffic.wx[0].humidity==87 && traffic.wx[0].rain==12);
    assert(traffic.total==1 && !traffic.direct && traffic.hops[0].count==1);
    assert(HEARD->entries[0].motion==255);
    preview_drive("weather");
    const char *other="_10090556c220s004g005t-03r000h00b09900";
    n=frame(f,"W7TEST",2,0)-6;
    memcpy(f+n,other,strlen(other));
    ring_put(f,n+strlen(other)); aprs_ui_tick();
    assert(traffic.wx[0].temp==-3 && traffic.wx[0].humidity==100);
    assert(traffic.direct==1 && traffic.total==2);
    press(8); EDITOR->selected=FIELD_NETWORK; press(4);
    preview_drive("network");
    press(4); assert(DRIVE->network && !strcmp(DRIVE->rx.routes[1],"K7WX-1>W7ACC-10*"));
    aprs_ui_page(page); assert(page_row(0,"Busy "));
    preview_drive("paths"); press(4);
    press(8); EDITOR->selected=FIELD_NEARBY; press(4);
    preview_drive("nearby"); assert(EDITOR->items>=2);
    press(7); assert(EDITOR->item==1);
    aprs_ui_test_ram[0x14d00]=0; aprs_ui_page(page); assert(page_row(2,"Waiting for GPS"));
    aprs_ui_test_ram[0x14d00]=0x20;
    press(8); assert(EDITOR->selected==FIELD_NEARBY);
    press(7); assert(EDITOR->selected==FIELD_MESSAGES);
    aprs_ui_page(page); assert(page_row(4,"> Messages                "));
    press(4); aprs_ui_page(page); assert(page_row(0,"MESSAGES") && page_row(2,"None received"));
    press(8); assert(EDITOR->selected==FIELD_MESSAGES);
    press(7); assert(EDITOR->selected==FIELD_ORIENTATION);
    aprs_ui_page(page); assert(page_row(5,"> Radar view  North up"));
    press(4); aprs_ui_page(page);
    assert(DRIVE->heading_up && page_row(5,"> Radar view  Track up"));
    press(7); aprs_ui_page(page); assert(page_row(6,"> List order  Newest"));
    press(4); aprs_ui_page(page); assert(LIST->nearest && page_row(6,"> List order  Nearest"));
    press(4); press(7); aprs_ui_page(page); assert(page_row(2,"> SmartBeacon Off"));
    press(4); assert(EDITOR->page==EDITOR_VALUE); press(7);
    assert(aprs_pref_smart(&aprs_settings_state()->draft) && !aprs_pref_smart(aprs_settings_active()));
    press(8); assert(!aprs_pref_smart(&aprs_settings_state()->draft)); /* BACK cancels */
#ifdef APRS_HOME_KEY_TRIAL
    press(7); assert(EDITOR->selected == FIELD_HOME_KEY);
#endif
    press(7); assert(EDITOR->selected==0);
    drive_fix(79000); drive_fix(82000);
    memcpy(aprs_ui_test_ram+0x14d0f,"45301600N",9);
    drive_fix(85000); assert(DRIVE->moving && DRIVE->course<5);
    unsigned cell=DRIVE->coverage_next;
    observe(146520000u,1,700,85000);
    assert(DRIVE->coverage[cell].hz==146520000u);
    w32(now,85000);
    n=frame(f,"K7TRK",2,0)-6;
    const char *track="!4548.00N/12030.00W>090/042";
    memcpy(f+n,track,strlen(track)); ring_put(f,n+strlen(track)); aprs_ui_tick();
    assert(HEARD->entries[0].motion==46 && DRIVE->rx.far_km10>0);
    {   /* A Mic-E comment that looks like weather at the fixed offsets is not. */
        struct wx_report before=traffic.wx[0];
        const char *mic="`(_fn\"Oj/]..............._220/004t048";
        n=frame(f,"K7MIC",9,0)-6;
        memcpy(f+n,mic,strlen(mic)); ring_put(f,n+strlen(mic)); aprs_ui_tick();
        assert(!strcmp(HEARD->entries[0].call,"K7MIC-9") && HEARD->entries[0].motion!=255);
        assert(!memcmp(&before,&traffic.wx[0],sizeof before));
        HEARD->entries[0]=HEARD->entries[1]; --HEARD->count;
        memmove(&HEARD->entries[1],&HEARD->entries[2],(HEARD->count-1)*sizeof HEARD->entries[0]);
    }
    EDITOR->selected=FIELD_RADAR; press(4);
    preview_drive("track"); assert(page_row(0,"TRACK") && EDITOR->radar_valid);
    press(0x0a); aprs_ui_page(page); assert(EDITOR->contact==1);
    press(0x0c); assert(EDITOR->page==EDITOR_HEARD_DETAIL);
    press(8); press(8);
    n=frame(f,"K7WX",1,1)-6;
    memcpy(f+n,wx,strlen(wx));
    for (unsigned i=0;i<14;++i) {
        f[n+34]=(uint8_t)('0'+i%10);
        ring_put(f,n+strlen(wx)); aprs_ui_tick();
    }
    assert(DRIVE->rx.graph[0].count==12);
    EDITOR->selected=FIELD_WX; press(4); press(4); preview_drive("trend");
    press(4); preview_drive("pressure");
    assert(DRIVE->graph==2 && !aprs_ui_test_ram[0x1c3f8]);
    screen(0,0); aprs_ui_test_ram[0xce9]=3; aprs_ui_test_ram[0xc94+0x68]=0x40;
    release(); aprs_ui_tick(); assert(!STATE->owned && !side_state.shown);
    native_press(0); assert(ADL_RECORD[3]==ADL_SCREEN_HOME);
    assert(adl_crc(ADL_RECORD,ADL_RECORD[5])==(ADL_RECORD[6]|ADL_RECORD[7]<<8));
    test_rssi[0]=0;
    memset(&dashboard_in,0,sizeof dashboard_in);
}

static unsigned text_frame(uint8_t *f,const char *src,const char *info)
{
    unsigned n=frame(f,src,0,0)-6;
    memcpy(f+n,info,strlen(info));
    return n+(unsigned)strlen(info);
}
static void test_messages(void)
{
    uint8_t *page=aprs_ui_test_ram+0xd1c, f[AFSK_MAX_FRAME];
    const unsigned now=BEACON_STATUS_ADDR+offsetof(struct beacon_status_timed,now_ms);
    static const char *const ignored[]={
        ":K7OTHER  :not ours{1", ":N7TST-7  :ack12", ":N7TST-7  :rejA1", ":N7TST-7  :?APRSP",
        ":N7TSTX   :longer call", ":N7TST-7  :", ":N7TST", "}K7FAR>APRS,TCPIP*", "}", "}>:", ":N7TST-7  :{12",
    };
    struct message_view m;
    static const struct aprs_call own={"N7TST",7};
    reset(); open_view();
    strcpy(aprs_settings_state()->active.packet.source.call,"N7TST");
    aprs_settings_state()->active.packet.source.ssid=7;
    aprs_settings_state()->draft=aprs_settings_state()->active;
    ring_written=0; w32(now,100000);
    for (unsigned i=0;i<sizeof ignored/sizeof ignored[0];++i) {
        ring_put(f,text_frame(f,"K7ABC",ignored[i])); aprs_ui_tick();
        assert(!DRIVE->inbox.message[0].from[0]);
    }
    ring_put(f,text_frame(f,"K7ABC",":N7TST-7  :Meet at the Snoqualmie rest area, use 146.520 when you get there{42")); aprs_ui_tick();
    assert(messages_unread()==1 && !strcmp(DRIVE->inbox.message[0].id,"42"));
    assert(side_state.event==ADL_EVENT_MESSAGE && side_state.event_until==100000+SIDE_MESSAGE_MS);
    /* A new station does not cut the card short; a retry is not a new message. */
    ring_put(f,text_frame(f,"K7NEW",">hi")); aprs_ui_tick(); assert(side_state.event==ADL_EVENT_MESSAGE);
    w32(now,130000);
    ring_put(f,text_frame(f,"K7ABC",":N7TST-7  :Meet at the Snoqualmie rest area, use 146.520 when you get there{42")); aprs_ui_tick();
    assert(messages_unread()==1 && DRIVE->inbox.message[0].when==130000 && !DRIVE->inbox.message[1].from[0]);
    /* From the internet, inside a third-party header; the sender is the author. */
    ring_put(f,text_frame(f,"W7GATE","}K7FAR-12>APRS,TCPIP,W7GATE*::N7TST    :ack is a word{7}ab")); aprs_ui_tick();
    assert(messages_unread()==2 && !strcmp(DRIVE->inbox.message[0].from,"K7FAR-12"));
    assert(!strcmp(DRIVE->inbox.message[0].text,"ack is a word") && !strcmp(DRIVE->inbox.message[0].id,"7"));
    EDITOR->page=EDITOR_SETTINGS; EDITOR->selected=FIELD_MESSAGES; aprs_ui_page(page);
    assert(page_row(4,"> Messages    2 new"));
    key(0x1d,4); aprs_ui_action(0x21); release(); aprs_ui_page(page);
    assert(page_row(0,"K7FAR-12  0s ago  1/2") && page_row(2,"ack is a word") && messages_unread()==1);
    key(0x1d,7); aprs_ui_action(0x21); release(); aprs_ui_page(page);
    assert(page_row(0,"K7ABC  0s ago  2/2") && !messages_unread());
    assert(page_row(2,"Meet at the Snoqualmie") && page_row(3,"rest area, use 146.520") && page_row(4,"when you get there"));
    assert(!aprs_ui_test_ram[0x1c3f8]); /* reading never transmits */
    /* Full length without a break, then arbitrary bytes. */
    char longest[90]=":N7TST-7  :"; memset(longest+11,'x',70); longest[81]=0;
    ring_put(f,text_frame(f,"K7ABC",longest)); aprs_ui_tick();
    assert(strlen(DRIVE->inbox.message[0].text)==67); EDITOR->item=0; aprs_ui_page(page);
    assert(page_row(4,"xxxxxxxxxxxxxxx "));
    for (unsigned i=0,seed=7;i<100000u;++i) {
        uint8_t raw[40]; unsigned size;
        for (unsigned k=0;k<sizeof raw;++k) { seed=seed*1664525u+1013904223u; raw[k]=(uint8_t)(seed>>24); }
        size=raw[39]%39u;
        if (i&1u) raw[0]='}'; else memcpy(raw,":N7TST   :",10);
        if (message_parse(raw,size,"K7ABC",&own,&m)) assert(!m.from[9] && !m.id[5] && !m.text[67]);
    }
    memset(&dashboard_in,0,sizeof dashboard_in);
}
static void test_motion(void)
{
    struct aprs_coordinate a={45*60000,-120*60000},b=a;
    unsigned course;
    /* 10 s at 60 knots is 1/6 NM: 166.7 units north, or 235.7 of longitude at 45 N. */
    b.latitude+=167; assert(aprs_geo_speed(&a,&b,10000,&course)==60 && course==360);
    b=a; b.longitude+=236; assert(aprs_geo_speed(&a,&b,10000,&course)==60 && course==90);
    b=a; b.latitude-=118; b.longitude-=167; assert(aprs_geo_speed(&a,&b,10000,&course)==60 && course==225);
    assert(aprs_geo_speed(&a,&a,10000,&course)==0);
    b=a; b.latitude+=30000; assert(aprs_geo_speed(&a,&b,10000,&course)<0);
    a.longitude=10800000-50; b=a; b.longitude=-10800000+68; assert(aprs_geo_speed(&a,&b,5000,&course)==60);
    reset(); a.latitude=45*60000; a.longitude=-120*60000;
    wipe(MOTION,sizeof *MOTION);
    motion_fix(&a,0); assert(!MOTION->valid);
    for (unsigned t=1000;t<=40000;t+=1000) { a.latitude+=17; motion_fix(&a,t); }
    assert(MOTION->valid && MOTION->speed_knots>=60 && MOTION->speed_knots<=62 && MOTION->course==360);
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
    /* A message to us: a card with the sender and the start of the text. */
    ring_put(f, text_frame(f, "K7ABC", ":N7TST-7  :Meet at the rest area at 5 please{9"));
    w32(now, 16900); aprs_ui_tick();
    assert(side_state.event == ADL_EVENT_MESSAGE && memmem(rec, ADL_SIZE, "K7ABC", 5));
    assert(memmem(rec, ADL_SIZE, "Meet at the rest area at 5", 26));
    DRIVE->inbox.message[0].from[0] = 0; DRIVE->inbox.unread = 0; --HEARD->count;
    side_state.event_until = 16900; side_state.shown = 0; /* its eight seconds end */
    /* Beacon held on band focus: the bar says so and taps stay stock. */
    dashboard_in.armed = 1; dashboard_in.pending = 1; dashboard_in.wait_reason = WAIT_BAND;
    dashboard_in.now_ms = 17000; dashboard_in.pending_since_ms = 17000u - 240000u;
    w16(flags, BEACON_PENDING);
    w32(now, 17000); aprs_ui_tick();
    assert(side_state.warn && memmem(rec, ADL_SIZE, "Select B to send  4m", 20));
    mapped = 0x55; key(3, 0x0d);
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
    assert(!side_state.shown); /* tuning a matching frequency cannot enter APRS */
    w32(channel_work(1),144390000); confirm_band(1,144390000);
    native_press(1);
    aprs_ui_test_ram[0xce9]=3;
    assert(rec[0] == 'A' && rec[1] == 'D' && rec[3] == ADL_SCREEN_HOME && side_state.shown);
    assert((rec[6] | rec[7] << 8) == adl_crc(rec, rec[5]) && (aprs_ui_test_ram[0x12423] & 1));
    assert(rec[ADL_HEADER] == ADL_CLEAR && (rec[ADL_HEADER + 1] | rec[ADL_HEADER + 2] << 8) == 160);
    /* Unchanged content is not rewritten. */
    aprs_ui_test_ram[0x12423] = 0;
    w32(now, 1700); aprs_ui_tick();
    assert(!(aprs_ui_test_ram[0x12423] & 1));
    /* A tap on the other half stays stock; a tap on the APRS half opens the page. */
    mapped = 0x77;
    /* The codes name the MAIN side and the other one, not left and right: B is MAIN here. */
    static const uint8_t other[]={0x05,0x06,0x23,0x24,0x25,0x26,0x27,0x2d,0x30};
    for (unsigned i=0;i<sizeof other;++i) { key(3, other[i]); assert(aprs_ui_action(0x21) == mapped && !STATE->pending_open); release(); }
    key(3, 0x1f); assert(!aprs_ui_action(0x21) && STATE->pending_open == 2);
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
    memcpy(aprs_ui_test_ram + 0x4a4, "2026.12 test\0\0\0", 16);
    memcpy(aprs_ui_test_ram + 0x4b4, "255343f", 8);
    screen(0x56, 1); aprs_ui_page(page);
    assert(rec[0] == 'A' && rec[3] == ADL_SCREEN_PANEL && ui_panel_kind(page) == PANEL_DETAIL &&
           !ui_panel_action(page) && !STATE->owned);
    {
        unsigned found = 0, i;
        for (i = ADL_HEADER; i + 13u < ADL_HEADER + rec[5]; ++i)
            found |= !memcmp(rec + i, "2026.12 test   255343f", 22);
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
    assert(side_state.warn && aprs_owner==APRS_NONE);
    memset(rec, 0x5a, ADL_SIZE);
    screen(0x21, 0); w32(0x670 + 0x20, 144390000u); w32(now, 4000); aprs_ui_tick();
    assert(rec[0] == 0x5a && rec[ADL_SIZE - 1] == 0x5a);
    screen(0, 0); memset(rec, 0, ADL_SIZE); w32(now, 5000); aprs_ui_tick();
    assert(rec[0] == 'A' && side_state.event == ADL_EVENT_NONE);
    /* Leaving home for a non-home class keeps the last valid home list (the
     * head only runs ADL_SCREEN_HOME on classes 1-4 + dual-watch), so there is
     * no stock VFO frame on the way out or back. A panel record belongs to
     * aprs_ui_page. */
    aprs_ui_test_ram[0xce9] = 6;                     /* stock MENU class */
    aprs_ui_test_ram[0x12423] = 0;
    screen(0x21, 0); w32(now, 5500); aprs_ui_tick();
    assert(rec[0] == 'A' && rec[3] == ADL_SCREEN_HOME && !side_state.shown &&
           !(aprs_ui_test_ram[0x12423] & 1));
    /* Transition gap (class 3 with dual-watch, but nonzero screen id): the
     * MENU press changes the screen id before the block class. Keep the
     * record through a short gap (no stock VFO frame)... */
    aprs_ui_test_ram[0xce9] = 3;
    aprs_ui_test_ram[0x12423] = 0;
    screen(0x21, 0); w32(now, 5600); aprs_ui_tick();
    assert(rec[0] == 'A' && rec[3] == ADL_SCREEN_HOME && !(aprs_ui_test_ram[0x12423] & 1));
    w32(now, 5600 + SIDE_GAP_MS - 1); aprs_ui_tick();
    assert(rec[0] == 'A' && !(aprs_ui_test_ram[0x12423] & 1));
    /* ...the gap restarts after leaving it... */
    aprs_ui_test_ram[0xce9] = 6; w32(now, 6590); aprs_ui_tick();
    aprs_ui_test_ram[0xce9] = 3; w32(now, 6595); aprs_ui_tick();
    w32(now, 6595 + SIDE_GAP_MS - 1); aprs_ui_tick();
    assert(rec[0] == 'A' && !(aprs_ui_test_ram[0x12423] & 1));
    /* ...but a gap that persists clears it, so ages can't freeze on screen. */
    w32(now, 6595 + SIDE_GAP_MS); aprs_ui_tick();
    assert(rec[0] == 0 && !side_state.shown && (aprs_ui_test_ram[0x12423] & 1));
    aprs_ui_test_ram[0x12423] = 0;
    screen(0, 0); w32(now, 7700); aprs_ui_tick();
    assert(rec[0] == 'A' && rec[3] == ADL_SCREEN_HOME && side_state.shown);
    rec[0] = 'A'; rec[3] = ADL_SCREEN_PANEL; w32(now, 8000); aprs_ui_tick();
    assert(rec[0] == 'A');
    screen(0, 0); w32(now, 8500); aprs_ui_tick();
    assert(rec[0] == 'A' && rec[3] == ADL_SCREEN_HOME && side_state.shown);
    /* Turning the APRS side off (service gone here) clears the retained list. */
    {
        uint32_t cookie = rd32(0x1c3f0u);
        w32(0x1c3f0u, 0);
        aprs_ui_test_ram[0x12423] = 0;
        w32(now, 8800); aprs_ui_tick();
        assert(rec[0] == 0 && !side_state.shown && (aprs_ui_test_ram[0x12423] & 1));
        w32(0x1c3f0u, cookie);
        aprs_ui_test_ram[0x12423] = 0;
        w32(now, 8900); aprs_ui_tick();
        assert(rec[0] == 'A' && rec[3] == ADL_SCREEN_HOME && side_state.shown);
    }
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
    ram[0xbf21] = 0; (void)aprs_menu_page(1, 0, 0, 0);
    for (i = 0; i < 8; ++i) assert(ram[0xd24 + 4*i + 1] != 0x55); /* our item is off this page */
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
/* Head identity gates: six ASCII digits, major 1, two-digit minor, 000.
 * Head 1.30 ("130000") must pass every gate; a single-digit minor check
 * rejected it and made 1.30 draw as an old head. */
static void test_head_versions(void)
{
    uint8_t *ram = aprs_ui_test_ram;
    reset();
    memcpy(ram + 0x12038, "121000", 6);
    assert(!head_has_confirm() && !head_has_adl() && !head_has_menu_label());
    memcpy(ram + 0x12038, "125000", 6);
    assert(head_has_confirm() && !head_has_adl() && !head_has_menu_label());
    memcpy(ram + 0x12038, "126000", 6);
    assert(head_has_confirm() && head_has_adl() && !head_has_menu_label());
    memcpy(ram + 0x12038, "127000", 6);
    assert(head_has_confirm() && head_has_adl() && head_has_menu_label());
    memcpy(ram + 0x12038, "130000", 6);
    assert(head_has_confirm() && head_has_adl() && head_has_menu_label());
    memcpy(ram + 0x12038, "131000", 6);
    assert(head_has_confirm() && head_has_adl() && head_has_menu_label());
    memcpy(ram + 0x12038, "130001", 6);          /* wrong regional suffix */
    assert(!head_has_confirm() && !head_has_adl() && !head_has_menu_label());
    memcpy(ram + 0x12038, "13a000", 6);          /* not a digit */
    assert(!head_has_confirm() && !head_has_adl() && !head_has_menu_label());
    memcpy(ram + 0x12038, "030000", 6);          /* wrong major */
    assert(!head_has_confirm() && !head_has_adl() && !head_has_menu_label());
}
#ifdef COMPANION
/* MENU > Modchip: slot labels in the top MENU, its own screen, and the
 * companion block (grant/revoke requests) plus 'M'/'m' for the phone TNC. */
static void test_modchip(void)
{
    uint8_t *ram = aprs_ui_test_ram, *page = ram + 0xd1c;
    const unsigned now = BEACON_STATUS_ADDR + offsetof(struct beacon_status_timed, now_ms);
#define COMP(f) (LINK_COMP_ADDR + (unsigned)offsetof(struct link_companion, f))
    unsigned i;
    reset();
    memcpy(ram + 0x12038, "128000", 6);
    /* Working list: 21 stock items, APRS (21), Modchip (22); page 3 shows 16..22. */
    for (i = 0; i < 21; ++i) { ram[0x11068 + 3*i] = 1; ram[0x11068 + 3*i + 2] = (uint8_t)(i + 3); }
    ram[0x11068 + 63] = 1; ram[0x11068 + 65] = 0x56;
    ram[0x11068 + 66] = 1; ram[0x11068 + 68] = MODCHIP_SCREEN;
    w16(0xbf26, 23); w16(0xbf22, 22); w16(0xbf20, 16); w16(0xbf24, 8); w16(0xbf1e, 22);
    for (i = 0; i < 8; ++i) { ram[0xd24 + 4*i] = 1; ram[0xd24 + 4*i + 1] = (uint8_t)(i + 18); }
    ram[0xd24 + 21] = 0x55;                                   /* APRS cell: Version's row */
    ram[0xd24 + 25] = MODCHIP_SCREEN - 1;                     /* Modchip cell: row 35 */
    (void)aprs_menu_page(1, 0, 0, 0);
    assert(ram[0xd24 + 21] == 1 && ram[0xd24 + 25] == MENU_SLOT_ROW0);
    assert(!memcmp(ram + 0xc94 + MENU_SLOT_OFFSET, "MODCHIP", 8));
    assert(ram[0xc94 + MENU_SLOT_OFFSET + MENU_SLOT_TEXT] == 1);           /* icon byte */
    assert(!memcmp(ram + 0xc94 + MENU_SLOT_OFFSET + MENU_SLOT_TEXT + 1, "Modchip", 8));
    for (i = MENU_SLOT_BYTES; i < MENU_SLOT_COUNT * MENU_SLOT_BYTES; ++i)
        assert(!ram[0xc94 + MENU_SLOT_OFFSET + i]);                          /* unused slots empty */
    /* Head 1.30 keeps the slots: the version gate must not reject 130000. */
    memcpy(ram + 0x12038, "130000", 6);
    ram[0xd24 + 21] = 0x55; ram[0xd24 + 25] = MODCHIP_SCREEN - 1;
    memset(ram + 0xc94 + MENU_SLOT_OFFSET, 0, MENU_SLOT_COUNT * MENU_SLOT_BYTES);
    (void)aprs_menu_page(1, 0, 0, 0);
    assert(head_has_menu_slots());
    assert(ram[0xd24 + 21] == 1 && ram[0xd24 + 25] == MENU_SLOT_ROW0);
    assert(!memcmp(ram + 0xc94 + MENU_SLOT_OFFSET, "MODCHIP", 8));
    /* A 1.27 head has no slot labels: the item leaves the end of the list. */
    memcpy(ram + 0x12038, "127000", 6);
    (void)aprs_menu_page(1, 0, 0, 0);
    assert(rd16(0xbf26) == 22 && rd16(0xbf22) == 21 && rd16(0xbf1e) == 21 && rd16(0xbf20) == 16);
    memcpy(ram + 0x12038, "128000", 6);

    /* The page, no module loaded. */
    test_stock_set_screen_below(ram, 2, 1);
    screen(MODCHIP_SCREEN, 2); ram[0xce9] = 0x1d;
    page[0] = 9; page[1] = MODCHIP_SCREEN - 1; page[2] = 0;  /* stock: 0x23 */
    aprs_ui_page(page);
    assert(page_row(0, "Modchip") && page_row(2, "> Remote control") && page_row(4, "  Link"));
    assert(page[1] == 85 && ui_panel_kind(page) == PANEL_LIST && ui_panel_action(page) == PANEL_SELECT);
    assert(ram[ADL_RAM] == ADL_MAGIC0 && ram[ADL_RAM + 3] == ADL_SCREEN_PANEL && !ram[COMP(watch)]);
    key(0x1d, PANEL_CONFIRM_KEY); assert(!aprs_ui_action(0x21) && !rd32(COMP(request))); release();

    /* rx7 running with its identity. */
    w32(0x1c00c, 0x1d000); w32(LINK_COMP_ADDR, LINK_COMP_MAGIC); w32(COMP(passes), 1234);
    ram[COMP(link)] = LINK_COMP_ACTIVE; w32(COMP(peer_age), 2u * LINK_COMP_PASSES_PER_S);
    ram[COMP(info)] = 1; ram[COMP(ip)] = 10; ram[COMP(ip) + 3] = 7; memcpy(ram + COMP(xver), "abc1234", 8);
    w32(now, 10000);
    page[0] = 9; page[1] = MODCHIP_SCREEN - 1; page[2] = 0;
    aprs_ui_page(page);
    assert(page_row(4, "  Link              Active") && page_row(5, "  XIAO            10.0.0.7"));
    assert(page_row(6, "  XIAO build       abc1234") && ram[COMP(watch)] == 1);
    /* Read-only diagnostics must ignore stale bytes left by an older module. */
    press(6); assert(modchip.selected == MODCHIP_LINK_ROW);
    press(4); assert(modchip.details);
    struct modchip_view diag;
    ram[COMP(version)] = LINK_COMP_DIAGNOSTICS;
    w16(COMP(diagnostics_pass), 1234);
    w32(COMP(accepted), 123); w32(COMP(errors), 7); w32(COMP(invalid), 2);
    modchip_fill(&diag,10000); assert(!diag.diagnostics);
    modchip_fill(&diag,10000); assert(!diag.diagnostics);
    w32(COMP(passes),1235); modchip_fill(&diag,10000); assert(!diag.diagnostics);
    w16(COMP(diagnostics_pass),1235); modchip_fill(&diag,10000); assert(!diag.diagnostics);
    w32(COMP(passes),1236); w16(COMP(diagnostics_pass),1236);
    modchip_fill(&diag,10000);
    assert(diag.diagnostics && diag.accepted == 123 && diag.errors == 7 && diag.invalid == 2);
    aprs_ui_page(page); assert(page_row(0,"Link details"));
    press(8); assert(!modchip.details && !pops && !rd32(COMP(request)) && !ram[0x1c3f8]);
    press(7); assert(modchip.selected == MODCHIP_REMOTE);
    ram[COMP(version)] = 0; modchip_fill(&diag,10000); assert(!diag.diagnostics);
    /* OK grants 30 minutes through the module's request word; holding repeats nothing. */
    key(0x1d, PANEL_CONFIRM_KEY);
    assert(!aprs_ui_action(0x21) && rd32(COMP(request)) == 30u * 60u * LINK_COMP_PASSES_PER_S);
    w32(COMP(request), 0);
    assert(!aprs_ui_action(0x22) && !aprs_ui_action(0x21) && !rd32(COMP(request)));
    release();
    w32(COMP(grant_left), 600u * LINK_COMP_PASSES_PER_S);
    page[0] = 9; page[1] = MODCHIP_SCREEN - 1; page[2] = 0; aprs_ui_page(page);
    assert(page_row(2, "> Remote control    10 min"));
    /* Again: Always. The tick tops the grant up, and only when it has run down a minute. */
    key(0x1d, 4); assert(!aprs_ui_action(0x21) && !rd32(COMP(request))); release();
    page[0] = 9; page[1] = MODCHIP_SCREEN - 1; page[2] = 0; aprs_ui_page(page);
    assert(page_row(2, "> Remote control    Always"));
    aprs_settings_state()->magic = APRS_SETTINGS_MAGIC;
    remote_tick(10000); assert(rd32(COMP(request)) == 30u * 60u * LINK_COMP_PASSES_PER_S);
    w32(COMP(request), 0); w32(COMP(grant_left), 1799u * LINK_COMP_PASSES_PER_S);
    remote_tick(10000); assert(!rd32(COMP(request)));
    w32(COMP(grant_left), 0); w32(0x1c00c, 0); remote_tick(10000); assert(!rd32(COMP(request)));   /* no module: nothing asked */
    w32(0x1c00c, 0x1d000);
    /* Once more: off, and it stays off. */
    key(0x1d, 4); assert(!aprs_ui_action(0x21) && rd32(COMP(request)) == LINK_COMP_REVOKE); release();
    w32(COMP(request), 0); remote_tick(10000); assert(!rd32(COMP(request)));
    /* Down to the phone TNC: QUICK turns it on through 'M', then 'm' ends it. */
    press(7);
    assert(aprs_owner == APRS_NONE);                          /* no APRS side: refused */
    key(0x1d, 4); assert(!aprs_ui_action(0x21) && !ram[0x1c3f8]); release();
    aprs_owner = 0; aprs_channel = 0;
    key(0x1d, 4); assert(!aprs_ui_action(0x21) && ram[0x1c3f8] == 'M'); release();
    aprs_owner = APRS_NONE;
    ram[0x1c3f8] = 0;
    w32(LINK_MSG_STATE_ADDR, LINK_MSG_STATE_MAGIC);
    ram[LINK_MSG_STATE_ADDR + offsetof(struct link_msg_state, authorized)] = 1;
    page[0] = 9; page[1] = MODCHIP_SCREEN - 1; page[2] = 0; aprs_ui_page(page);
    assert(page_row(3, "> Phone TNC             On"));
    key(0x1d, PANEL_CONFIRM_KEY); assert(!aprs_ui_action(0x21) && ram[0x1c3f8] == 'm'); release();
    /* A module that stopped counting is gone after two seconds. */
    w32(now, 13000);
    page[0] = 9; page[1] = MODCHIP_SCREEN - 1; page[2] = 0; aprs_ui_page(page);
    assert(page_row(4, "  Link           No module"));
    /* BACK (and MENU) pop to the top MENU from the tick, once per press;
     * leaving removes the panel record. */
    key(0x1d, 8); assert(!aprs_ui_action(0x21) && !pops);
    assert(!aprs_ui_action(0x22)); aprs_ui_tick();
    assert(pops == 1 && rd16(0x13983) == 1 && ram[0x139d7] == 1 && !ram[ADL_RAM]);
    aprs_ui_tick(); assert(pops == 1);
    release();
    test_stock_set_screen_below(ram, 2, 1);
    screen(MODCHIP_SCREEN, 2); ram[0xce9] = 0x1d;
    key(0x1d, 1); assert(!aprs_ui_action(0x21)); release(); assert(pops == 2);

#undef COMP
}
#endif
#ifdef APRS_STORAGE_ENABLE
/* With a data flash behind the settings and a bank of 32 channels: what the page and the tick make of a
 * save that fails, and what a power cycle brings back. */
static uint8_t flash[2][APRS_RECORD_BYTES];
static unsigned flash_fails, erases;
static int flash_read(void *c, unsigned slot, uint8_t *to) { (void)c; memcpy(to, flash[slot], APRS_RECORD_BYTES); return 1; }
static int flash_erase(void *c, unsigned slot) { (void)c; ++erases; if (flash_fails) return 0; memset(flash[slot], 0xff, APRS_RECORD_BYTES); return 1; }
static int flash_program(void *c, unsigned slot, unsigned at, const uint8_t *from) { (void)c; memcpy(flash[slot] + at, from, 8); return 1; }
static int flash_poll(void *c) { (void)c; return 1; }
static void flash_finish(void *c) { (void)c; }
const struct aprs_store_io *aprs_dataflash_io(void)
{
    static const struct aprs_store_io io = {flash_read, flash_erase, flash_program, flash_poll, flash_finish};
    return &io;
}
void *aprs_dataflash_context(void) { return 0; }
int aprs_dataflash_safe(void) { return 1; }
static uint32_t store_now;
static void store_pass(void)
{
    w32(BEACON_STATUS_ADDR + offsetof(struct beacon_status_timed, now_ms), store_now += 100);
    if (rd32(LINK_COMP_ADDR) == LINK_COMP_MAGIC) ++aprs_ui_test_ram[LINK_COMP_ADDR + offsetof(struct link_companion, passes) + 3];   /* the module runs */
    aprs_ui_tick(); aprs_settings_step(store_now, 1);
}
static void store_passes(unsigned n) { while (n--) store_pass(); }
static void power_cycle(void)
{
    channel_reset(); reset(); store_now = 0; keep_reset(); modchip_reset();
#ifdef APRS_F_SWAP
    aprs_home_boot();
#endif
    memcpy(aprs_ui_test_ram + 0x12038, "132000", 6); aprs_ui_test_ram[0xcfc] = 0x40;
    for (unsigned i = 0; i < 2; ++i) {
        const uint32_t w = channel_work(i);
        w32(w, i ? 443550000u : 146490000u); aprs_ui_test_ram[w + 8] = 0x10; aprs_ui_test_ram[w + 14] = 0x80;
        aprs_ui_test_ram[0x13981 + i] = 0x27; confirm_band(i, rd32(w));
    }
}
static void test_store_channels(void)
{
    static const uint8_t origin[APRS_ORIGIN_BYTES] = {0x08, 0xbb, 0x42, 0x90};
    unsigned c, before;
    assert(APRS_CHANNELS == 32);
    memset(flash, 0xff, sizeof flash); flash_fails = 0; power_cycle();
    for (c = 0; c < 32; ++c) {
        assert(aprs_settings_remember(APRS_RESUME_WORD(c & 1, c), origin, 1)); while (aprs_settings_busy()) aprs_settings_step(0, 1);
        power_cycle(); store_passes(3);
        assert(tune.active && tune.band == (c & 1) && aprs_channel == c && rd32(channel_work(c & 1)) == aprs_profiles[c].hz);
        before = erases; store_passes(50); assert(erases == before);              /* what is stored is not stored again */
        exit_channel(0); store_passes(3);
    }
    /* The dial, then a save that works; the next one fails, once; a later save of anything lets it try again. */
    assert(aprs_settings_remember(APRS_RESUME_WORD(0, 8), origin, 1)); while (aprs_settings_busy()) aprs_settings_step(0, 1);
    power_cycle(); store_passes(3); assert(aprs_channel == 8);
    dial_steps[0] = 1; store_passes(60); assert(aprs_channel == 9 && aprs_settings_resume() == APRS_RESUME_WORD(0, 9));
    flash_fails = 1; before = erases;
    dial_steps[0] = 1; store_passes(200); assert(aprs_channel == 10 && erases == before + 1 && aprs_settings_resume() == APRS_RESUME_WORD(0, 9));
    flash_fails = 0; store_passes(50); assert(erases == before + 1);
    assert(aprs_settings_save(1)); store_passes(120); assert(!aprs_settings_busy() && aprs_settings_resume() == APRS_RESUME_WORD(0, 10));
    power_cycle(); store_passes(3); assert(aprs_channel == 10);
    exit_channel(0); store_passes(60); assert(!aprs_settings_resume());
    power_cycle(); store_passes(50); assert(!tune.active);
}
static int store_title(const char *text)
{
    uint8_t *page = aprs_ui_test_ram + 0xd1c;
    page[0] = 9; page[1] = MODCHIP_SCREEN - 1; page[2] = 0; aprs_ui_page(page);
    return page_row(0, text);
}
static void modchip_open(void)
{
    uint8_t *ram = aprs_ui_test_ram;
    power_cycle(); test_stock_set_screen_below(ram, 2, 1); screen(MODCHIP_SCREEN, 2); ram[0xce9] = 0x1d;
    w32(0x1c00c, 0x1d000); w32(LINK_COMP_ADDR, LINK_COMP_MAGIC); w32(LINK_COMP_ADDR + offsetof(struct link_companion, passes), 1234);
}
static void modchip_ok(void) { (void)store_title(""); key(0x1d, PANEL_CONFIRM_KEY); assert(!aprs_ui_action(0x21)); release(); }
static void test_store_remote(void)
{
    const unsigned request = LINK_COMP_ADDR + offsetof(struct link_companion, request), left = LINK_COMP_ADDR + offsetof(struct link_companion, grant_left);
    unsigned before;
    memset(flash, 0xff, sizeof flash); flash_fails = 0;
    modchip_open(); w32(left, 600u * LINK_COMP_PASSES_PER_S);
    modchip_ok(); assert(store_title("Saving Always..."));
    store_passes(60); assert(store_title("Modchip  ") && aprs_settings_remote());
    modchip_open(); store_passes(2); assert(aprs_settings_remote() && rd32(request) != LINK_COMP_REVOKE && page_row(0, "") && mc.always == 2);
    /* Off: revoked in that very press, not stored, said so, and one erase only. */
    flash_fails = 1; before = erases; w32(request, 0); w32(left, 600u * LINK_COMP_PASSES_PER_S);
    (void)store_title(""); key(0x1d, PANEL_CONFIRM_KEY); assert(!aprs_ui_action(0x21) && rd32(request) == LINK_COMP_REVOKE); release();
    w32(request, 0); w32(left, 0); store_passes(200);
    assert(erases == before + 1 && !rd32(request) && aprs_settings_remote() && store_title("Off not saved: OK retries"));
    /* OK tries once more and revokes again; it never grants from here. */
    modchip_ok(); w32(request, 0); store_passes(200);
    assert(erases == before + 2 && !rd32(request) && store_title("Off not saved: OK retries"));
    /* A power cycle now brings Always back, and the page says Always, not Off. */
    { uint8_t kept[sizeof flash]; memcpy(kept, flash, sizeof flash);
      modchip_open(); store_passes(2); assert(mc.always == 2 && aprs_settings_remote() && store_title("Modchip  ") && page_row(2, "> Remote control    Always"));
      assert(!memcmp(kept, flash, sizeof flash)); }
    modchip_ok(); store_passes(60); assert(store_title("Off not saved: OK retries"));
    flash_fails = 0; modchip_ok(); store_passes(60);
    assert(!aprs_settings_remote() && store_title("Modchip  ") && page_row(2, "> Remote control       Off"));
    modchip_open(); store_passes(2); assert(!aprs_settings_remote() && mc.always == 1 && !rd32(request));
}
#endif
#ifdef APRS_HOME_KEY_TRIAL
static void test_home_route(void)
{
    reset();
    assert(EDITOR->home_seen == 0x7801u && EDITOR->home_blank == 0x7801u);
    aprs_ui_test_ram[0xe2a] = '1';
    aprs_test_home_keys[1] = 4;
    memcpy(aprs_ui_test_ram+0xe37,"MONI ",5);
    aprs_ui_tick();
    assert(EDITOR->home_seen == 0x783fu && EDITOR->home_blank == 0x7833u);
    reset_editor();
    assert(EDITOR->home_seen == 0x783fu && EDITOR->home_blank == 0x7833u);
    aprs_ui_test_ram[0xe2a] = '2'; screen(1,1); aprs_ui_tick();
    assert(EDITOR->home_seen == 0x783fu); /* overlapping non-Home labels */
    for (unsigned pos = 0; pos < 15; ++pos) {
        unsigned choice = (pos+1)%15, column = pos%5;
        reset();
        assert(aprs_settings_apply_with_home_key(choice, 1));
        aprs_ui_test_ram[0xe2a] = '1' + pos/5;
        key(3, 0x13 + (column+1)%5);
        assert(!aprs_ui_action(0x21) && !STATE->pending_open);
        key(3, 0x13 + column);
        mapped = 73;
        assert(aprs_ui_action(0x21) == 73 && !STATE->pending_open);
        mapped = 0;
        aprs_test_home_keys[column] = 3;
        assert(!aprs_ui_action(0x21) && !STATE->pending_open);
        assert((EDITOR->home_seen & (1u << choice)) && !(EDITOR->home_blank & (1u << choice)));
        aprs_test_home_keys[column] = 0;
        assert(!aprs_ui_action(0x21) && STATE->pending_open);
        aprs_ui_tick();
        assert(pushes == 1 && STATE->owned && !aprs_ui_test_ram[0x1c3f8]);
    }
    /* On dual watch the relocated key toggles the focused band, not the menu. */
    for (unsigned b = 0; b < 2; ++b) {
        reset();
        memcpy(aprs_ui_test_ram+0x12038,"127000",6);
        aprs_ui_test_ram[0xcfc] = 0x40;
        aprs_ui_test_ram[0x1397b] = 0x8b | (b<<6);
        aprs_ui_test_ram[0xce9] = 3+b;
        unsigned original = b ? 441700000 : 146520000;
        w32(channel_work(b),original);
        confirm_band(b,original);
        assert(aprs_settings_apply_with_home_key(8, 1));
        aprs_ui_test_ram[0xe2a] = '2';
        key(3+b, 0x15);
        assert(!aprs_ui_action(0x21) && STATE->pending_open == 3+b);
        aprs_ui_tick(); release();
        assert(channel_ready() && aprs_owner == b && !pushes && !aprs_ui_test_ram[0x1c3f8]);
        key(3+b, 0x15);
        assert(!aprs_ui_action(0x21));
        aprs_ui_tick(); release();
        assert(!tune.active && rd32(channel_work(b)) == original);
    }
    for (unsigned change = 0; change < 4; ++change) {
        reset();
        assert(aprs_settings_apply_with_home_key(6, 1));
        aprs_ui_test_ram[0xe2a] = '2';
        key(3, 0x13);
        assert(!aprs_ui_action(0x21) && STATE->pending_open);
        if (change == 0) aprs_ui_test_ram[0xe2a] = '3';
        if (change == 1) aprs_test_home_keys[0] = 2;
        if (change == 2) memcpy(aprs_ui_test_ram+0xe2d,"SCAN ",5);
        if (change == 3) assert(aprs_settings_apply_with_home_key(7, 1));
        aprs_ui_tick();
        assert(!pushes && !STATE->owned && !STATE->controls.open && !tune_calls);
    }
}
#ifdef APRS_STORAGE_ENABLE
static void test_home_save(void)
{
    memset(flash, 0xff, sizeof flash); flash_fails = 0; power_cycle();
#ifdef APRS_F_SWAP
    uint8_t origin[APRS_ORIGIN_BYTES] = {0};
    aprs_preferences_encode(flash[0], &aprs_settings_state()->active, 1);
    flash[0][APRS_RECORD_HOME_KEY] = 8;
    aprs_origin_encode(flash[0], origin);
    power_cycle();
    assert(current_home_key()==3 && aprs_settings_home_key()==3);
    assert(aprs_ui_test_ram[0x1c7e2]==15 && aprs_ui_test_ram[0x1c7ee]==3);
#endif
    test_stock_set_screen_below(aprs_ui_test_ram, 2, 1);
    screen(0x56, 2); aprs_ui_test_ram[0xce9] = 0x1d;
    uint8_t *page = aprs_ui_test_ram + 0xd1c;
    page[0] = 9; page[1] = 85;
    aprs_ui_page(page); release();
    assert(MENU_FROM_TOP(STATE) && EDITOR->page == EDITOR_SETTINGS);
    press(6); assert(EDITOR->selected == FIELD_HOME_KEY);
    aprs_ui_page(page); press(PANEL_CONFIRM_KEY); assert(EDITOR->page == EDITOR_VALUE);
#ifdef APRS_F_SWAP
    EDITOR->home_seen |= 1u << 6;
    EDITOR->home_blank &= ~(1u << 6);
#endif
    unsigned original = current_home_key();
    for (unsigned step = original; step < 6; ++step) press(6);
    aprs_ui_page(page);
#ifdef APRS_F_LAYOUT
    assert(page_row(5,"New F-1/3  SKIP"));
#elif defined(APRS_F_SWAP)
    assert(page_row(5,"SKIP moves to F-3/5"));
#endif
    press(PANEL_CONFIRM_KEY);
    assert(EDITOR->home_key == 6 && aprs_settings_home_key()==original && !aprs_settings_busy());
    aprs_ui_page(page);
    assert(page_row(0,"Pin APRS F-2/1  Save all?") && page_row(5,"> Save & apply"));
    press(PANEL_CONFIRM_KEY); assert(aprs_settings_busy());
    store_passes(60);
#ifdef APRS_F_SWAP
    assert(current_home_key()==3 && aprs_settings_home_key() == 6);
    assert(aprs_settings_state()->journal.record[APRS_RECORD_HOME_KEY] == 8);
    aprs_ui_page(page);
    assert(page_row(0,"Saved. Restart for pin"));
#endif
    power_cycle();
    assert(aprs_settings_home_key() == 6 && current_home_key() == 6);
    key(3, 0x17); assert(!aprs_ui_action(0x21) && !STATE->pending_open);
    aprs_ui_test_ram[0xe2a] = '2';
    key(3, 0x13); assert(!aprs_ui_action(0x21) && STATE->pending_open);
    aprs_test_home_keys[0] = 1;
    aprs_ui_tick(); assert(!tune_calls && !pushes);
}
#ifdef APRS_F_SWAP
/* Synthetic key IDs: stock position n (1..15) holds ID n, and 15 is APRS's blank. */
static unsigned swap_id(unsigned pin, unsigned position)
{
    unsigned dest = pin ? pin : 15;
    return position == dest ? 15 : position == 15 ? dest : position;
}
static void swap_rows(unsigned pin)
{
    assert(current_home_key() == pin);
    for (unsigned n = 1; n <= 15; ++n) assert(aprs_ui_test_ram[F_ROWS + n - 1] == swap_id(pin, n));
}
/* Show the page holding this position as stock would: from the cached rows, less one ID the
 * mode hides (0: none). Then press the position. The mapper answers for the key shown there. */
static void swap_press(unsigned position, unsigned hidden)
{
    const unsigned row = (position - 1) / 5, column = (position - 1) % 5;
    aprs_ui_test_ram[0xe2a] = (uint8_t)('1' + row);
    for (unsigned i = 0; i < 5; ++i) {
        unsigned id = aprs_ui_test_ram[F_ROWS + 5 * row + i];
        if (id == 15 || id == hidden) id = 0;
        aprs_test_home_keys[i] = (uint8_t)id;
        memcpy(aprs_ui_test_ram + 0xe2d + 5 * i, id ? "KEY  " : "     ", 5);
    }
    mapped = aprs_test_home_keys[column] ? 0x40u + aprs_test_home_keys[column] : 0;
    key(3, 0x13 + column);
}
/* Every position: APRS answers only at its own, and all others keep stock's action. */
static void swap_touch(unsigned pin)
{
    const unsigned dest = pin ? pin : 15;
    for (unsigned hide = 0; hide < 2; ++hide)
        for (unsigned n = 1; n <= 15; ++n) {
            const unsigned id = swap_id(pin, n);
            swap_press(n, hide ? id : 0);
            assert(aprs_ui_action(0x21) == (id == 15 || hide ? 0 : 0x40u + id));
            assert(!!STATE->pending_open == (n == dest));
            aprs_ui_test_ram[0xe2a] = '9'; mapped = 0;   /* the page is gone: the press is dropped */
            release();
            assert(!STATE->pending_open && !STATE->owned && !tune.active && !pushes);
        }
}
static void swap_stored(unsigned pin)
{
    const struct aprs_journal *j = &aprs_settings_state()->journal;
    assert(aprs_settings_home_key() == pin && j->slot < 2);
    assert(flash[j->slot][93] == (pin ? pin : 15));
}
static void test_swap_boot(void)
{
    for (unsigned pin = 0; pin < 15; ++pin) {
        /* Nothing stored: the F-1/3 preset. */
        memset(flash, 0xff, sizeof flash); flash_fails = 0; power_cycle();
        assert(aprs_settings_home_key() == 3);
        swap_rows(3); swap_touch(3);
        /* A save on its way, then a power cut before its commit: no trace of it. */
        assert(aprs_settings_save_with_home_key(3, 1)); store_passes(60); swap_stored(3);
        const unsigned other = pin == 3 ? 8 : pin;
        assert(aprs_settings_save_with_home_key(other, 1)); store_passes(6);
        assert(aprs_settings_busy() && aprs_settings_state()->home_pending == other);
        assert(aprs_settings_home_key() == 3); swap_rows(3);
        power_cycle();
        assert(!aprs_settings_busy() && aprs_settings_state()->home_pending == 3);
        swap_stored(3); swap_rows(3);
        /* Failed: the same. */
        flash_fails = 1; assert(aprs_settings_save_with_home_key(other, 1)); store_passes(60); flash_fails = 0;
        assert(!aprs_settings_busy() && aprs_settings_home_key() == 3); swap_rows(3);
        power_cycle(); swap_stored(3); swap_rows(3);
        /* Finished: stored, but rows and touch stay as they were until the restart. */
        assert(aprs_settings_save_with_home_key(other, 1)); store_passes(60);
        assert(!aprs_settings_busy()); swap_stored(other); swap_rows(3); swap_touch(3);
        power_cycle(); swap_stored(other); swap_rows(other); swap_touch(other);
        if (pin != other) {     /* the preset again, now by choice */
            assert(aprs_settings_save_with_home_key(pin, 1)); store_passes(60);
            swap_stored(pin); swap_rows(other);
        }
        for (unsigned again = 0; again < 2; ++again) {
            power_cycle(); swap_stored(pin); swap_rows(pin); swap_touch(pin);
        }
        /* A press left alone does start APRS. */
        swap_press(pin ? pin : 15, 0);
        assert(!aprs_ui_action(0x21) && STATE->pending_open);
        aprs_ui_tick(); assert(tune.active && !aprs_ui_test_ram[0x1c3f8]);
        release();
    }
    puts("APRS F swap: 15 destinations, preset and restore, save against active, power cycle, filtered rows and touch passed");
}
#endif
#endif
#endif
#ifdef APRS_F_LAYOUT
static void test_layout_controls(void)
{
    memset(flash,0xff,sizeof flash); flash_fails=0; power_cycle();
    test_stock_set_screen_below(aprs_ui_test_ram,2,1);
    screen(0x56,2); aprs_ui_test_ram[0xce9]=0x1d;
    uint8_t *page=aprs_ui_test_ram+0xd1c;
    page[0]=9; page[1]=85;
    /* Re-enter while a save is queued. The pending station edits must
     * survive until the journal has copied and verified them. */
    aprs_settings_state()->draft.interval_s=420;
    assert(aprs_settings_save(1));
    aprs_ui_page(page); release();
    assert(!STATE->owned && aprs_settings_state()->draft.interval_s==420);
    store_passes(60);
    aprs_ui_page(page); release();
    assert(STATE->owned && aprs_settings_state()->active.interval_s==420);
    press(6); press(6);
    assert(EDITOR->selected==FIELD_LAYOUT);
    aprs_ui_page(page); press(PANEL_CONFIRM_KEY);
    aprs_ui_page(page); assert(page_row(2,"> F-1/1  V/M"));
    press(PANEL_CONFIRM_KEY);
    for(unsigned i=0;i<9;++i) press(6);
    press(PANEL_CONFIRM_KEY); /* old first-choice panel must not stage a swap */
    assert(EDITOR->page==EDITOR_VALUE && !aprs_settings_busy());
    aprs_ui_page(page);
    assert(page_row(4,"New F-1/1  GPS") && page_row(5,"New F-2/5  V/M"));
    press(PANEL_CONFIRM_KEY);
    assert(EDITOR->selected==FIELD_SAVE && !aprs_settings_busy());
    aprs_ui_page(page); press(PANEL_CONFIRM_KEY);
    assert(aprs_settings_busy());
    store_passes(60); aprs_ui_page(page);
    assert(page_row(0,"Saved. Restart for pin"));
    swap_rows(3);
    power_cycle();
    assert(current_home_key()==3);
    assert(aprs_ui_test_ram[F_ROWS]==10 && aprs_ui_test_ram[F_ROWS+9]==1);
    assert(aprs_ui_test_ram[F_ROWS+2]==15 && aprs_ui_test_ram[F_ROWS+14]==3);
    puts("F-list cross-page swap keeps APRS, saves via OK and activates on reboot");
}
#endif
int main(void)
{
#ifdef APRS_STORAGE_ENABLE
    test_resume(); test_store_channels(); test_store_remote();
#ifdef APRS_HOME_KEY_TRIAL
    test_home_save();
#endif
#ifdef APRS_F_LAYOUT
    test_layout_controls();
#elif defined(APRS_F_SWAP)
    test_swap_boot();
#endif
    puts("APRS target UI with storage: 32 resume channels, one try for each failed save, Off revokes at once and is honest passed");
    return 0;
#else
#ifdef APRS_HOME_KEY_TRIAL
    test_home_route();
#endif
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

    test_messages(); test_motion(); test_radio_pages();
    test_last_heard_back();
    test_native();
    test_resume(); test_channel_dial();
    test_radar_channels();
    test_monitor();
    test_side();
    test_head_versions();
    test_menu();
    puts("APRS target UI: deferred stock navigation, displayed explicit commands, key consumption, "
         "repeats, stock-overlay suspension/resume at exact depth and leave guards passed");
#ifdef COMPANION
    test_modchip();
    printf("modchip glue passed\n");
#endif
    return 0;
#endif
}
