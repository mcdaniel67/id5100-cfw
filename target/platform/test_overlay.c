/* Host tests for overlay.c. Built with ASan/UBSan. The page sits between
 * guard bytes, so any write outside the 32 x 8 buffer fails the test. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

struct frame { uint8_t guard_lo[64]; uint8_t page[PAGE_BYTES]; uint8_t guard_hi[64]; };
static struct frame f;
static struct overlay o;
static uint32_t spare0;

static void version_page(void)
{
    memset(&f, 0xA5, sizeof f);
    memset(f.page, ' ', sizeof f.page);
    memcpy(f.page + PAGE_HDR + PAGE_COLS + 7, "CPU M  NOCALL", 13);
}
static int guards_ok(void)
{
    for (unsigned i = 0; i < 64; i++)
        if (f.guard_lo[i] != 0xA5 || f.guard_hi[i] != 0xA5) return 0;
    return 1;
}
static void line(unsigned n, char *out) { memcpy(out, f.page + PAGE_HDR + n * PAGE_COLS, PAGE_COLS); out[PAGE_COLS] = 0; }

static void test_defaults_after_reset(void)
{
    char s[PAGE_COLS + 1];
    version_page();
    memset(&o, 0x77, sizeof o);                 /* stale pool garbage */
    spare0 = 0;                                 /* plat_entry cleared it */
    overlay_apply(&spare0, &o, f.page);
    CHECK(spare0 == OVL_INIT_MAGIC);
    CHECK(o.mode == OVL_MARQUEE && o.line == 0);
    line(0, s);
    CHECK(strncmp(s, "73 DE NOCALL", 12) == 0);
    CHECK(guards_ok());
}

static void test_marquee_scrolls(void)
{
    char a[PAGE_COLS + 1], b[PAGE_COLS + 1];
    version_page(); spare0 = 0; overlay_apply(&spare0, &o, f.page);
    o.speed = 1;
    overlay_apply(&spare0, &o, f.page); line(0, a);
    overlay_apply(&spare0, &o, f.page); line(0, b);
    CHECK(strcmp(a, b) != 0);
    CHECK(a[2] == b[1]);                        /* shifted left by one */
    CHECK(guards_ok());
}

static void test_only_on_version_page(void)
{
    version_page(); spare0 = 0; overlay_apply(&spare0, &o, f.page);
    memset(f.page, ' ', sizeof f.page);
    memcpy(f.page + PAGE_HDR + PAGE_COLS + 7, "Call  ", 6);   /* another page */
    uint8_t before[sizeof f.page];
    memcpy(before, f.page, sizeof before);
    overlay_apply(&spare0, &o, f.page);
    CHECK(memcmp(before, f.page, sizeof before) == 0);
}

static void test_text_and_ticks(void)
{
    char s[PAGE_COLS + 1];
    version_page(); spare0 = 0; overlay_apply(&spare0, &o, f.page);
    o.mode = OVL_TEXT; o.line = 6; o.col = 2; o.width = 10;
    memcpy(o.text, "HI\x01THERE", 8); o.text_len = 8;
    overlay_apply(&spare0, &o, f.page); line(6, s);
    CHECK(memcmp(s, "  HI THERE  ", 12) == 0);  /* control char -> space, padded */
    o.mode = OVL_TICKS; o.line = 6; o.col = 0; o.width = 26; o.tick = 0x1234;
    overlay_apply(&spare0, &o, f.page); line(6, s);
    CHECK(strncmp(s, "NOCALL TICK 00001235", 20) == 0);
    CHECK(guards_ok());
}

static void test_never_line1_and_clamps(void)
{
    version_page(); spare0 = 0; overlay_apply(&spare0, &o, f.page);
    o.mode = OVL_TEXT; o.line = 1; o.col = 0; o.width = 26;
    memcpy(o.text, "XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX", 32); o.text_len = 32;
    overlay_apply(&spare0, &o, f.page);
    CHECK(memcmp(f.page + PAGE_HDR + PAGE_COLS + 7, "CPU M", 5) == 0);
    /* hostile settings: everything out of range */
    for (int round = 0; round < 20000; round++) {
        version_page();
        uint8_t *raw = (uint8_t *)&o;
        for (unsigned i = 0; i < sizeof o; i++) raw[i] = (uint8_t)rand();
        spare0 = OVL_INIT_MAGIC;
        overlay_apply(&spare0, &o, f.page);
        CHECK(guards_ok());
        CHECK(memcmp(f.page + PAGE_HDR + PAGE_COLS + 7, "CPU M", 5) == 0);
        if (failures) break;
    }
}

int main(void)
{
    test_defaults_after_reset();
    test_marquee_scrolls();
    test_only_on_version_page();
    test_text_and_ticks();
    test_never_line1_and_clamps();
    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    printf("overlay: all tests passed\n");
    return 0;
}
