/* Qualification marker in the observed blank F3 last-slot label. No actions. */
#include "../../platform/plat.h"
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
void aprs_home_badge(char band)
{
    static const char header[5] = {'F', '-', '3', ' ', ' '};
    static const char marker[5] = {'A', 'P', 'R', 'S', ' '};
    unsigned i, blank = 1, ours = 1;
    uint8_t screen = rd8(0xce9u);
    if (screen < 1 || screen > 4 || rd8(0xacfcu) || rd8(0x13983u) || rd8(0x13984u)) return;
    for (i = 0; i < 5; ++i) {
        uint8_t c = rd8(0xe41u + i);
        if (rd8(0xe28u + i) != (uint8_t)header[i]) return;
        if (c != ' ') blank = 0;
        if (c != (uint8_t)marker[i] && (i != 4u || (c != 'A' && c != 'B' && c != '!'))) ours = 0;
    }
    if (!blank && !ours) return; /* never replace an assigned stock label */
    for (i = 0; i < 4; ++i) wr8(0xe41u + i, (uint8_t)marker[i]);
    /* A/B: armed band. '!': a due beacon is held by the radio's band/frequency. */
    wr8(0xe45u, band == 'A' || band == 'B' || band == '!' ? (uint8_t)band : ' ');
    ++badge_writes;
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
