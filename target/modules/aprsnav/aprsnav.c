/* RAM prototype: qualified blank F3 slot opens the stock version text page.
 * Read-only APRS status. Arming is deliberately absent until input interception. */
#include "../../platform/plat.h"
void dashboard_page(uint8_t *, struct overlay *);
void badge_tick(void);
void page(uint8_t *, struct overlay *);
void tick(void);
MODULE_HEADER_HOOKS(1, page, tick);
uint32_t ui_open_count;
uint8_t ui_owned, ui_command, ui_previous_down;
struct nav_event { uint32_t sequence; uint8_t cls, code, detail, pad; };
struct nav_event ui_events[16];
uint32_t ui_event_count;
static uint8_t last_class, last_code, last_detail;
#ifdef APRSNAV_HOST_TEST
extern uint8_t aprsnav_test_ram[0x20000];
extern void aprsnav_test_slots(uint8_t *);
extern void aprsnav_test_push(uint16_t, uint16_t);
static uint8_t rd8(uint32_t a) { return aprsnav_test_ram[a]; }
#define STOCK_SLOTS aprsnav_test_slots
#define STOCK_PUSH aprsnav_test_push
#else
static uint8_t rd8(uint32_t a) __attribute__((noipa));
static uint8_t rd8(uint32_t a) { return *(volatile uint8_t *)a; }
#define STOCK_SLOTS ((void (*)(uint8_t *))0xfff39b15u)
#define STOCK_PUSH ((void (*)(uint16_t, uint16_t))0xfff5423eu)
#endif
static unsigned screen(void) { return (unsigned)rd8(0x13983u) << 8 | rd8(0x13984u); }
static int home_slot(void)
{
    static const char header[5] = {'F','-','3',' ',' '};
    uint8_t slots[5];
    unsigned i, s = rd8(0xce9u);
    if (s < 1 || s > 4 || screen() || rd8(0xacfcu)) return 0;
    for (i = 0; i < 5; ++i) if (rd8(0xe28u+i) != (uint8_t)header[i]) return 0;
    /* Resolve current stock slot again; a visually blank but assigned slot
     * must never be claimed. This is the same getter used by stock dispatch. */
    STOCK_SLOTS(slots);
    return slots[4] == 0;
}
void page(uint8_t *buf, struct overlay *o)
{
    dashboard_page(buf, o);
    if (ui_owned && screen() == 0x56u) {
        static const char title[] = "APRS STATUS / BACK TO EXIT";
        unsigned i;
        for (i = 0; i < PAGE_COLS; ++i)
            buf[PAGE_HDR + PAGE_COLS + i] = i < sizeof title-1 ? (uint8_t)title[i] : ' ';
    }
}
void tick(void)
{
    uint8_t cls = rd8(0x12046u), code = rd8(0x12047u), detail = rd8(0x12048u);
    unsigned down = cls || code || detail;
    unsigned open = ui_command == 'O';
    if (ui_event_count < 16 && (cls != last_class || code != last_code || detail != last_detail)) {
        struct nav_event *r = &ui_events[ui_event_count];
        r->cls = cls; r->code = code; r->detail = detail; r->pad = 0;
        r->sequence = ui_event_count+1; ++ui_event_count;
    }
    last_class = cls; last_code = code; last_detail = detail;
    ui_command = 0;
    if (!ui_previous_down && cls == 3 && code == 0x17 && !detail) open = 1;
    ui_previous_down = (uint8_t)down;
    if (ui_owned && screen() != 0x56u) ui_owned = 0;
    if (open && !ui_owned && home_slot() && rd8(0x139d7u) < 5) {
        ui_owned = 1;
        STOCK_PUSH(0x56, 0);
        if (screen() == 0x56u) ++ui_open_count;
        else ui_owned = 0;
    }
    if (!ui_owned) badge_tick();
}
