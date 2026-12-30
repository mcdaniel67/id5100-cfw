/* APRS marker in a blank Home soft key. No actions. */
#include "../../platform/plat.h"
#include "../../ui/home_key.h"
#ifdef APRS_LIVE_BADGE
#include <stddef.h>
#include "../../service/runner.h"
#include "../../settings/runtime.h"
#endif
void page(uint8_t *buf, struct overlay *o) { (void)buf; (void)o; }
void tick(void);
MODULE_HEADER_HOOKS(1, 0, tick);
uint32_t badge_writes;
#ifdef MODULE_HOST_TEST
extern uint8_t homebadge_test_ram[0x20000];
static uint8_t rd8(uint32_t a) { return homebadge_test_ram[a]; }
static void wr8(uint32_t a, uint8_t b) { homebadge_test_ram[a] = b; }
#else
static uint8_t rd8(uint32_t a) __attribute__((noipa));
static uint8_t rd8(uint32_t a) { return *(volatile uint8_t *)a; }
static void wr8(uint32_t a, uint8_t b) __attribute__((noipa));
static void wr8(uint32_t a, uint8_t b) { *(volatile uint8_t *)a = b; }
#endif
void aprs_home_badge_at(char band, unsigned key)
{
    unsigned addr = home_key_addr(key);
    if (!home_key_code(key)) return;
    static const char marker[5] = {'A', 'P', 'R', 'S', ' '};
    unsigned i;
    uint8_t label[5];
    uint8_t screen = rd8(0xce9u);
    if (screen < 1 || screen > 4 || rd8(0xacfcu) || rd8(0x13983u) || rd8(0x13984u)) return;
    for (i = 0; i < 5; ++i) {
        if (rd8(0xe28u + i) != home_key_header(key, i)) return;
        label[i] = rd8(addr + i);
    }
    if (!home_key_label_ok(label)) return;
    for (i = 0; i < 4; ++i) wr8(addr + i, (uint8_t)marker[i]);
    /* A/B: armed band. '!': a due beacon is held by the radio's band/frequency. */
    wr8(addr + 4u, band == 'A' || band == 'B' || band == '!' ? (uint8_t)band : ' ');
    ++badge_writes;
}

void aprs_home_badge(char band)
{
    aprs_home_badge_at(band, 0);
}

void tick(void)
{
#ifdef APRS_LIVE_BADGE
    const uint32_t armed = BEACON_STATUS_ADDR + offsetof(struct beacon_status, armed);
    const uint32_t band = APRS_SETTINGS_ADDR + offsetof(struct aprs_settings, active) +
        offsetof(struct aprs_preferences, band);
    const uint32_t revision = BEACON_STATUS_ADDR + offsetof(struct beacon_status, rev);
    const uint32_t magic = BEACON_STATUS_ADDR;
    if (rd8(magic) != 'R' || rd8(magic+1) != 'U' ||
        rd8(magic+2) != 'N' || rd8(magic+3) != '1' ||
        rd8(revision) || rd8(revision+1) != BEACON_STATUS_TIMED_REV ||
        rd8(APRS_SETTINGS_ADDR) != 'S' || rd8(APRS_SETTINGS_ADDR+1) != 'E' ||
        rd8(APRS_SETTINGS_ADDR+2) != 'T' || rd8(APRS_SETTINGS_ADDR+3) != '1') return;
    if (rd8(armed) || rd8(armed+1) || rd8(armed+2) || rd8(armed+3)) {
        aprs_home_badge((rd8(band) & APRS_PREF_TX_B) ? 'B' : 'A');
        return;
    }
#endif
    aprs_home_badge(' ');
}
