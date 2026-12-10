#include <assert.h>
#include <string.h>
#include <stdio.h>
#define APRS_LIVE_BADGE
#include "../modules/homebadge/homebadge.c"
uint8_t homebadge_test_ram[0x20000];
static uint8_t before[0x20000];
int main(void)
{
    memcpy(homebadge_test_ram + BEACON_STATUS_ADDR, "RUN1", 4);
    homebadge_test_ram[BEACON_STATUS_ADDR + offsetof(struct beacon_status, rev) + 1] = BEACON_STATUS_TIMED_REV;
    memcpy(homebadge_test_ram + APRS_SETTINGS_ADDR, "SET1", 4);
    homebadge_test_ram[0xce9] = 3;
    memcpy(homebadge_test_ram + 0xe28, "F-3  DUP  TONE REC  SCOPE     ", 30);
    memcpy(before, homebadge_test_ram, sizeof before);
    tick(); assert(badge_writes == 1);
    assert(!memcmp(homebadge_test_ram + 0xe41, "APRS ", 5));
    /* Exactly the five observed display bytes may change. */
    for (unsigned a = 0; a < sizeof before; ++a)
        if (a < 0xe41 || a >= 0xe46) assert(homebadge_test_ram[a] == before[a]);
    tick(); assert(badge_writes == 2);
    memcpy(homebadge_test_ram + 0xe41, "MONI ", 5);
    tick(); assert(badge_writes == 2 && !memcmp(homebadge_test_ram + 0xe41, "MONI ", 5));
    memcpy(homebadge_test_ram + 0xe41, "     ", 5);
    homebadge_test_ram[0xe2a] = '2'; tick(); assert(badge_writes == 2);
    homebadge_test_ram[0xe2a] = '3'; homebadge_test_ram[0x13984] = 1;
    tick(); assert(badge_writes == 2);
    homebadge_test_ram[0x13984] = 0; homebadge_test_ram[0xce9] = 6;
    tick(); assert(badge_writes == 2);
    homebadge_test_ram[0xce9] = 3;
    homebadge_test_ram[BEACON_STATUS_ADDR + offsetof(struct beacon_status, armed) + 3] = 1;
    tick();
    assert(!memcmp(homebadge_test_ram + 0xe41, "APRSA", 5));
    homebadge_test_ram[APRS_SETTINGS_ADDR + offsetof(struct aprs_settings, active) +
        offsetof(struct aprs_preferences, band)] = 1;
    tick();
    assert(!memcmp(homebadge_test_ram + 0xe41, "APRSB", 5));
    homebadge_test_ram[BEACON_STATUS_ADDR + offsetof(struct beacon_status, armed) + 3] = 0;
    tick();
    assert(!memcmp(homebadge_test_ram + 0xe41, "APRS ", 5));
    /* The '!' warning is ours: it may be written and replaced, never left stale. */
    aprs_home_badge('!');
    assert(!memcmp(homebadge_test_ram + 0xe41, "APRS!", 5));
    aprs_home_badge('A');
    assert(!memcmp(homebadge_test_ram + 0xe41, "APRSA", 5));
    aprs_home_badge('?');
    assert(!memcmp(homebadge_test_ram + 0xe41, "APRS ", 5));
    puts("home marker: exact five-byte writes, F3/home/menu guards, assigned slot preservation passed");
    return 0;
}
