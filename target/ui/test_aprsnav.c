#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "../modules/aprsnav/aprsnav.c"
uint8_t aprsnav_test_ram[0x20000];
static unsigned pushes, badges, assigned;
void dashboard_page(uint8_t *buf, struct overlay *o) { (void)buf; (void)o; }
void badge_tick(void) { ++badges; }
void aprsnav_test_slots(uint8_t *p) { memset(p, 0, 5); p[4] = (uint8_t)assigned; }
void aprsnav_test_push(uint16_t id, uint16_t state)
{
    assert(id == 0x56 && state == 0);
    ++pushes; aprsnav_test_ram[0x13984] = 0x56;
}
int main(void)
{
    uint8_t buf[PAGE_BYTES] = {0}; struct overlay o = {0};
    aprsnav_test_ram[0xce9] = 3;
    memcpy(aprsnav_test_ram+0xe28, "F-3  ", 5);
    tick(); assert(!pushes && badges == 1);
    aprsnav_test_ram[0x12046] = 3; aprsnav_test_ram[0x12047] = 0x17;
    tick(); assert(pushes == 1 && ui_owned && ui_open_count == 1);
    tick(); assert(pushes == 1); /* held input cannot open repeatedly */
    page(buf, &o); assert(!memcmp(buf+PAGE_HDR+PAGE_COLS, "APRS STATUS", 11));
    aprsnav_test_ram[0x13984] = 0; tick(); assert(!ui_owned && pushes == 1);
    aprsnav_test_ram[0x12046] = aprsnav_test_ram[0x12047] = 0; tick();
    assigned = 5;
    aprsnav_test_ram[0x12046] = 3; aprsnav_test_ram[0x12047] = 0x17;
    tick(); assert(pushes == 1); /* preserve a real stock assignment */
    assigned = 0; ui_command = 'O'; aprsnav_test_ram[0x139d7] = 5;
    tick(); assert(pushes == 1); /* stack capacity guard */
    aprsnav_test_ram[0x139d7] = 0; aprsnav_test_ram[0x13984] = 1; ui_command = 'O';
    tick(); assert(pushes == 1); /* never open over another stock menu */
    assert(!aprsnav_test_ram[0x1c3f8] && !aprsnav_test_ram[0x1c440]);
    puts("APRS RAM navigation: one-shot entry, stock-slot/menu/stack guards and read-only TX passed");
    return 0;
}
