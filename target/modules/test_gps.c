/* Host test for the GPS readout module: exact strings the page rows must
 * carry for each shape of the fix block, plus the version-page guard.
 * Built by `make -C target/modules check`. */
#include <stdio.h>
#include <string.h>
#include "../platform/plat.h"

void page(uint8_t *buf, struct overlay *o);
void gps_host_clear(void);
void gps_host_poke(uint32_t addr, uint8_t val);
extern uint8_t no_fix_policy;

#define A_STATE   0x13909u
#define A_MODE    0x13B7Eu
#define A_AGE_S   0x13B7Fu
#define A_AGE_B   0x13B80u
#define A_LAT     0x13B8Au
#define A_LON     0x13B8Eu
#define A_AUX     0x13B92u

static const uint8_t lat_4716[4] = { 0x2F, 0x41, 0xDC, 0x4E };   /* 47 16.860N */
static const uint8_t lon_12220[4] = { 0x7A, 0x4F, 0xBA, 0x57 };  /* 122 20.410W */

static uint8_t buf[PAGE_BYTES];
static struct overlay ov;

static void poke(uint32_t addr, const uint8_t *bytes, unsigned n)
{
    unsigned i;
    for (i = 0; i < n; i++) gps_host_poke(addr + i, bytes[i]);
}

/* A blank version page: signature row 1, distinctive header bytes. */
static void build_page(void)
{
    unsigned i;
    memset(buf, ' ', sizeof buf);
    for (i = 0; i < PAGE_HDR; i++) buf[i] = (uint8_t)(0xA0u + i);
    memcpy(buf + PAGE_HDR + PAGE_COLS + 7, "CPU M  NI7O", 11);
}

/* The fix block the radio carries right now (live peek, 1.28). */
static void live_block(void)
{
    gps_host_clear();
    gps_host_poke(A_STATE, 1);
    gps_host_poke(A_MODE, 0);
    gps_host_poke(A_AGE_S, 0xFF);
    gps_host_poke(A_AGE_B, 0xFF);
    gps_host_poke(A_AGE_B + 1u, 0xFF);
    poke(A_LAT, lat_4716, 4);
    poke(A_LON, lon_12220, 4);
    gps_host_poke(A_AUX + 2u, 0x0E);
    gps_host_poke(A_AUX + 3u, 0xEC);
}

static int row_eq(unsigned r, const char *want)
{
    const uint8_t *p = buf + PAGE_HDR + r * PAGE_COLS;
    size_t n = strlen(want), i;
    for (i = 0; i < PAGE_COLS; i++)
        if (p[i] != (uint8_t)(i < n ? want[i] : ' ')) {
            printf("row %u: got '%.*s', want '%s'\n", r, (int)PAGE_COLS,
                   (const char *)p, want);
            return 0;
        }
    return 1;
}

#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

int main(void)
{
    unsigned i;

    /* 1. the live block: no fix, stored position, three inhibit reasons */
    live_block();
    build_page();
    page(buf, &ov);
    CHECK(row_eq(4, "S1 M0 FF FFFF INHIBIT 3"));
    CHECK(row_eq(5, "4716.8600N 12220.4100W"));
    CHECK(row_eq(6, "2F41DC4E 7A4FBA57 00000EEC"));
    for (i = 0; i < PAGE_HDR; i++) CHECK(buf[i] == (uint8_t)(0xA0u + i));
    CHECK(buf[PAGE_HDR + PAGE_COLS + 7] == 'C');          /* row 1 intact */

    /* 2. a fix every clause accepts: state 3, mode 2, age pair set */
    live_block();
    gps_host_poke(A_STATE, 3);
    gps_host_poke(A_MODE, 2);
    gps_host_poke(A_AGE_S, 0x12);
    gps_host_poke(A_AGE_B, 0x00);
    gps_host_poke(A_AGE_B + 1u, 0x30);
    build_page();
    page(buf, &ov);
    CHECK(row_eq(4, "S3 M2 12 0030 BEACON OK"));
    CHECK(row_eq(5, "4716.8600N 12220.4100W"));

    /* 3. a valid fix whose aux is the invalid sentinel: one reason */
    live_block();
    gps_host_poke(A_STATE, 3);
    gps_host_poke(A_MODE, 3);
    gps_host_poke(A_AGE_S, 0x00);
    gps_host_poke(A_AGE_B, 0x00);
    gps_host_poke(A_AGE_B + 1u, 0x00);
    poke(A_AUX, (const uint8_t *)"\x7F\xFF\xFF\xFF", 4);
    build_page();
    page(buf, &ov);
    CHECK(row_eq(4, "S3 M3 00 0000 INHIBIT 1"));

    /* 4. one stale sentinel alone is enough (slot set, bound none) */
    gps_host_poke(A_AUX, 0x00);
    gps_host_poke(A_AUX + 3u, 0x10);
    gps_host_poke(A_AGE_B, 0xFF);
    gps_host_poke(A_AGE_B + 1u, 0xFF);
    build_page();
    page(buf, &ov);
    CHECK(row_eq(4, "S3 M3 00 FFFF INHIBIT 1"));

    /* 5. zeroed init record: no hemisphere byte, no verdict */
    gps_host_clear();
    build_page();
    page(buf, &ov);
    CHECK(row_eq(4, "S0 M0 00 0000 INHIBIT 3"));
    CHECK(row_eq(5, "---------- -----------"));
    CHECK(row_eq(6, "00000000 00000000 00000000"));

    /* 6. garbage everywhere stays printable and says 4 */
    gps_host_clear();
    gps_host_poke(A_STATE, 0xFF);
    gps_host_poke(A_MODE, 0xFF);
    gps_host_poke(A_AGE_S, 0xFF);
    gps_host_poke(A_AGE_B, 0xFF);
    gps_host_poke(A_AGE_B + 1u, 0xFF);
    for (i = 0; i < 12; i++) gps_host_poke(A_LAT + i, 0xFF);
    build_page();
    page(buf, &ov);
    CHECK(row_eq(4, "SF MF FF FFFF INHIBIT 4"));
    CHECK(row_eq(5, "---------- -----------"));

    /* 7. out-of-range degrees and a minute word >= 60.000 are rejected */
    live_block();
    gps_host_poke(A_LAT, 91);                       /* latitude past 90 */
    build_page();
    page(buf, &ov);
    CHECK(row_eq(5, "---------- 12220.4100W"));
    live_block();
    gps_host_poke(A_LAT + 1u, 0xEA);                /* 60000/1000' = 60.000' */
    gps_host_poke(A_LAT + 2u, 0x60);
    build_page();
    page(buf, &ov);
    CHECK(row_eq(5, "---------- 12220.4100W"));

    /* 8. anything that is not the version page is left alone */
    memset(buf, ' ', sizeof buf);
    memcpy(buf + 3, "SOME OTHER SCREEN", 17);
    {
        uint8_t before[PAGE_BYTES];
        memcpy(before, buf, sizeof buf);
        page(buf, &ov);
        CHECK(memcmp(before, buf, sizeof buf) == 0);
    }

    /* 9. the opt-in policy turns the same block into MANUAL OK */
    live_block();
    no_fix_policy = 1;
    build_page();
    page(buf, &ov);
    CHECK(row_eq(4, "S1 M0 FF FFFF MANUAL OK"));

    /* 10. but it never waives a broken container */
    poke(A_AUX, (const uint8_t *)"\x7F\xFF\xFF\xFF", 4);
    build_page();
    page(buf, &ov);
    CHECK(row_eq(4, "S1 M0 FF FFFF INHIBIT 4"));

    /* 11. and a measured fix still reads BEACON OK under it */
    gps_host_clear();
    gps_host_poke(A_STATE, 3);
    gps_host_poke(A_MODE, 2);
    gps_host_poke(A_AGE_S, 0x12);
    gps_host_poke(A_AGE_B + 1u, 0x30);
    gps_host_poke(A_AUX + 3u, 0x01);
    poke(A_LAT, lat_4716, 4);
    poke(A_LON, lon_12220, 4);
    build_page();
    page(buf, &ov);
    CHECK(row_eq(4, "S3 M2 12 0030 BEACON OK"));
    no_fix_policy = 0;

    printf("gps: rows, verdicts and the page guard all as specified\n");
    return 0;
}
