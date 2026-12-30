#include <assert.h>
#include <string.h>
#include <stdio.h>
#define APRS_LIVE_BADGE
#include "../modules/homebadge/homebadge.c"
uint8_t homebadge_test_ram[0x20000];
static uint8_t before[0x20000];
static void check_positions(void)
{
    static const unsigned addr[] = {0xe2d, 0xe32, 0xe37, 0xe3c, 0xe41};
    static const char *const header[] = {"F-1  ", "F-2  ", "F-3  "};
    for (unsigned row = 0; row < 3; ++row) {
        for (unsigned col = 0; col < 5; ++col) {
            unsigned key = (row * 5 + col + 1) % 15;
            unsigned writes = badge_writes;
            unsigned code = 0x13 + col;
#ifndef APRS_HOME_KEY_TRIAL
            if (key) code = 0;
#endif
            assert(home_key_page(key) == row + 1);
            assert(home_key_addr(key) == addr[col]);
            assert(home_key_code(key) == code);
            for (unsigned i = 0; i < 5; ++i)
                assert(home_key_header(key, i) == (unsigned)header[row][i]);
            assert(!home_key_header(key, 5));

            memset(homebadge_test_ram + 0xe2d, ' ', 25);
            memcpy(homebadge_test_ram + 0xe28, header[(row + 1) % 3], 5);
            aprs_home_badge_at('A', key);
            assert(badge_writes == writes);
            memcpy(homebadge_test_ram + 0xe28, header[row], 5);
            memcpy(before, homebadge_test_ram, sizeof before);
            if (code) memcpy(before + addr[col], "APRSB", 5);
            aprs_home_badge_at('B', key);
            assert(badge_writes == writes + !!code);
            assert(!memcmp(before, homebadge_test_ram, sizeof before));

            memcpy(homebadge_test_ram + addr[col], "SCAN ", 5);
            aprs_home_badge_at('!', key);
            assert(!memcmp(homebadge_test_ram + addr[col], "SCAN ", 5));
        }
    }
    for (unsigned key = 15; key < 256; ++key) {
        assert(!home_key_page(key) && !home_key_addr(key));
        assert(!home_key_code(key) && !home_key_header(key, 0));
        aprs_home_badge_at('A', key);
    }
}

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
    assert(!home_key_label_ok((const uint8_t *)"APRSX"));
    assert(!home_key_label_ok((const uint8_t *)"    A"));
    assert(!home_key_label_ok((const uint8_t *)"APR  "));
    check_positions();
    puts("home marker: exact five-byte writes, F3/home/menu guards, assigned slot preservation passed");
    return 0;
}
