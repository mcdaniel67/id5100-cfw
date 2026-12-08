#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../modules/dashboard/dashboard.c"
uint8_t dashboard_test_ram[0x20000];
#define RB 0x1e800u                          /* where the integrated build puts RX state */
static void w32(unsigned a, uint32_t n)
{
    for (unsigned i = 0; i < 4; ++i) dashboard_test_ram[a+i] = (uint8_t)(n >> (24-8*i));
}
static void w16(unsigned a, uint16_t n)
{
    dashboard_test_ram[a] = (uint8_t)(n >> 8); dashboard_test_ram[a+1] = (uint8_t)n;
}
static void row(uint8_t *buf, unsigned r, const char *s)
{
    unsigned n = (unsigned)strlen(s);
    assert(n <= PAGE_COLS);
    assert(!memcmp(buf + PAGE_HDR + r * PAGE_COLS, s, n));
}
/* One CRC-good frame record as the receiver stores it: len, seq, AX.25 bytes.
 * data[7..13] is the source field, one left-shifted ASCII character per octet. */
static void frame(unsigned slot, const char *call, unsigned ssid, unsigned len)
{
    unsigned at = RB + slot * (unsigned)sizeof(struct afsk_frame), i;
    for (i = 0; i < AFSK_MAX_FRAME; ++i) dashboard_test_ram[at + 4 + i] = (uint8_t)((unsigned)' ' << 1);
    for (i = 0; call[i] && i < 6; ++i) dashboard_test_ram[at + 4 + 7 + i] = (uint8_t)((unsigned)call[i] << 1);
    dashboard_test_ram[at + 4 + 13] = (uint8_t)(0x60u | (ssid << 1));
    w16(at, (uint16_t)len);
    w16(at + 2, (uint16_t)slot);
}
int main(void)
{
    struct { uint8_t lo[32], buf[PAGE_BYTES], hi[32]; } f;
    uint8_t before[PAGE_BYTES];
    struct overlay o = {0};
    memset(&f, 0xa5, sizeof f);
    memset(f.buf, ' ', sizeof f.buf);
    memcpy(before, f.buf, sizeof before);
    page(f.buf, &o);
    assert(!memcmp(before, f.buf, sizeof before)); /* wrong page untouched */
    memcpy(f.buf + PAGE_HDR + PAGE_COLS + 7, "CPU M", 5);
    w32(RUN_FIELD(magic), BEACON_STATUS_MAGIC);
    dashboard_test_ram[RUN_FIELD(rev)+1] = BEACON_STATUS_TIMED_REV;
    w32(0x1c3f0, 0x53564331u); w32(0x1b700, 0x41525831u);
    dashboard_test_ram[0x1b705] = 1;
    w32(0x1b72c, 99);
    page(f.buf, &o);
    row(f.buf, 0, "APRS DISARMED");
    row(f.buf, 2, "GPS WAIT");
    assert(!memcmp(f.buf + PAGE_HDR + 2*PAGE_COLS + 20, "RX RUN", 6));
    row(f.buf, 3, "TX 0");
    /* Slots skipped before the first completed burst are worth showing. */
    w16(RUN_FIELD(skipped), 2); page(f.buf, &o);
    row(f.buf, 3, "TX 0  SKIP 2");
    w16(RUN_FIELD(skipped), 0); page(f.buf, &o);
    row(f.buf, 4, "NEXT --");
    row(f.buf, 5, "RX 99 OV 0");
    /* Page row 6 is the permanent binding's command row: this adapter clears it. */
    assert(!memcmp(f.buf + PAGE_HDR + 6*PAGE_COLS, "                          ", PAGE_COLS));
    /* Real live-receiver bytes, not the obsolete manual-position block. */
    dashboard_test_ram[0x13909] = 1; dashboard_test_ram[0x14d00] = 0x20;
    memcpy(dashboard_test_ram + 0x14d0f, "47168700N122204110W", 19);
    w32(RUN_FIELD(armed), 1);
    w32(BEACON_STATUS_ADDR + offsetof(struct beacon_status_timed, now_ms), 1000);
    w32(RUN_FIELD(next_slot), 123001);
    page(f.buf, &o);
    row(f.buf, 0, "APRS ARMED");
    row(f.buf, 2, "GPS FIX CN87tg");      /* locator from the validated fix */
    assert(!memcmp(f.buf + PAGE_HDR + 2*PAGE_COLS + 20, "RX RUN", 6));
    row(f.buf, 4, "NEXT 123s");
    /* Newest source callsign from the receiver's ring (no age: no timestamp). */
    w32(0x1b724, RB); w32(0x1b728, 1);
    frame(0, "JUPITR", 9, 32);
    page(f.buf, &o);
    row(f.buf, 5, "RX 99 OV 0");
    assert(!memcmp(f.buf + PAGE_HDR + 5*PAGE_COLS + PAGE_COLS - 13, "LAST JUPITR-9", 13));
    /* Wrap to the previous slot and read a plain station, not the newest slot. */
    w32(0x1b728, 2);
    frame(1, "N6ABC", 0, 25);
    page(f.buf, &o);
    assert(!memcmp(f.buf + PAGE_HDR + 5*PAGE_COLS + PAGE_COLS - 10, "LAST N6ABC", 10));
    /* A record still being filled publishes len 0: no callsign, no garbage. */
    frame(1, "N6ABC", 0, 0);
    page(f.buf, &o);
    assert(!memchr(f.buf + PAGE_HDR + 5*PAGE_COLS + 10, 'N', PAGE_COLS - 10));
    /* Non-callsign bytes and short frames are rejected. */
    frame(1, "N6ABC", 0, 32);
    dashboard_test_ram[RB + (unsigned)sizeof(struct afsk_frame) + 4 + 7] = 0x01;
    page(f.buf, &o);
    assert(!memchr(f.buf + PAGE_HDR + 5*PAGE_COLS + 10, 'N', PAGE_COLS - 10));
    frame(1, "N6ABC", 0, 13);
    page(f.buf, &o);
    assert(!memchr(f.buf + PAGE_HDR + 5*PAGE_COLS + 10, 'N', PAGE_COLS - 10));
    /* A corrupt ring pointer is bounds-checked, not followed. */
    frame(1, "N6ABC", 0, 32);
    w32(0x1b724, 0x2ff00u); page(f.buf, &o);
    assert(!memchr(f.buf + PAGE_HDR + 5*PAGE_COLS + 10, 'N', PAGE_COLS - 10));
    w32(0x1b724, 0u); page(f.buf, &o);
    assert(!memchr(f.buf + PAGE_HDR + 5*PAGE_COLS + 10, 'N', PAGE_COLS - 10));
    w32(0x1b724, 0x1fff0u); page(f.buf, &o);   /* ring would run past RAM */
    assert(!memchr(f.buf + PAGE_HDR + 5*PAGE_COLS + 10, 'N', PAGE_COLS - 10));
    /* Rendering only reads our fake radio RAM. */
    assert(dashboard_test_ram[0x1c3f8] == 0 && dashboard_test_ram[0x1c440] == 0);
    for (unsigned i = 0; i < 32; ++i) assert(f.lo[i] == 0xa5 && f.hi[i] == 0xa5);
    for (unsigned i = 0; i < PAGE_HDR; ++i) assert(f.buf[i] == ' ');
    assert(!memcmp(f.buf + PAGE_HDR + PAGE_COLS + 7, "CPU M", 5));
    puts("dashboard: page guard, locator, real GPS adapter, RX callsign ring, "
         "bounds and buffer guards passed");
    return 0;
}
