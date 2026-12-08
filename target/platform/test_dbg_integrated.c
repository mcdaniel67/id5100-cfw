/* Host tests for the INTEGRATED_BUILD profile (protocol v4).
 *
 * Build with -DINTEGRATED_BUILD so plat.h selects the integrated region layout;
 * the default (v2) profile is covered by test_dbg_core.c, which must keep
 * passing unchanged. Run both (tests/test_dbg_integrated.py does).
 *
 * What matters here: the module region stops before the APRS receive state, so
 * a module image or a module hook can never occupy 0x1E800-0x1F7FF, while raw
 * reads/writes stay a general low-level capability (unchanged by design).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#ifndef INTEGRATED_BUILD
#error "build this test with -DINTEGRATED_BUILD"
#endif

static uint8_t ram[0x20000], io_space[0x10000];
static uint8_t passed[4096];
static unsigned npassed;
static int busy;

static uint8_t *cell(uint32_t a)
{
    if (a < 0x20000u) return &ram[a];
    if (a >= 0x80000u && a < 0x90000u) return &io_space[a - 0x80000u];
    printf("FAIL access outside the map: 0x%08x\n", a);
    failures++;
    static uint8_t junk;
    return &junk;
}
static void pass(uint8_t b) { passed[npassed++] = b; }
static uint8_t rd8(uint32_t a) { return *cell(a); }
static void wr8(uint32_t a, uint8_t v) { *cell(a) = v; }
static int tx_busy(const struct plat_pool *p) { (void)p; return busy; }
static uint32_t last_call;
static uint32_t call(uint32_t fn) { last_call = fn; return 0xABCD0000u | (fn & 0xFFFF); }
static const struct dbg_io io = { pass, rd8, wr8, tx_busy, call };

static struct plat_pool pool;

static void reset(void) { memset(&pool, 0, sizeof pool); npassed = 0; busy = 0; }

static void feed_bytes(const uint8_t *b, size_t n)
{
    for (size_t i = 0; i < n; i++) dbg_feed(&pool, b[i], &io);
}

static void send_cmd(const char *ascii)
{
    static const uint8_t pre[4] = { 0xFE, 0xFE, 0x7E, 0x7E };
    feed_bytes(pre, 4);
    feed_bytes((const uint8_t *)ascii, strlen(ascii));
    dbg_feed(&pool, 0xFD, &io);
}

static const char *reply(void)
{
    static char s[DBG_TX_MAX + 1];
    unsigned n = pool.tx_pending;
    if (n < 6 || pool.tx[0] != 0xFE || pool.tx[1] != 0xFE || pool.tx[2] != 0x7E ||
        pool.tx[3] != 0x7E || pool.tx[n - 1] != 0xFD) return "<bad frame>";
    memcpy(s, pool.tx + 4, n - 5);
    s[n - 5] = 0;
    return s;
}

/* The profile itself. */
static void test_profile(void)
{
    CHECK(DBG_VERSION == '4');
    CHECK(DBG_PROFILE == '4');
    CHECK(MOD_LO == 0x1D000u);
    CHECK(MOD_HI == 0x1E800u);            /* modules end before RX state */
    CHECK(RX_STATE_LO == MOD_HI);
    CHECK(RX_STATE_HI == 0x1F800u);
    CHECK(UTIL_LO == RX_STATE_HI);        /* utility unchanged, above RX state */
    CHECK(MOD_MAX == 0x1800u);
    CHECK(MOD_HDR == 16u);
    CHECK(sizeof(struct ram_module) == MOD_HDR);
}

static void test_ping(void)
{
    reset();
    send_cmd("P");
    CHECK(strcmp(reply(), "pNI7O4") == 0);
    CHECK(npassed == 0);
}

/* Load bounds: a module image must fit MOD_LO..MOD_HI. */
static void test_load_bounds(void)
{
    CHECK(mod_load_ok(MOD_LO, MOD_MAX));                  /* exactly the region */
    CHECK(!mod_load_ok(MOD_LO, MOD_MAX + 1));             /* one byte too big */
    CHECK(mod_load_ok(0x1E700u, 0x100u));                 /* ends exactly at MOD_HI */
    CHECK(!mod_load_ok(0x1E700u, 0x104u));                /* reaches into RX state */
    CHECK(!mod_load_ok(0x1E800u, 0x100u));                /* starts in RX state */
    CHECK(!mod_load_ok(0x1F000u, 0x100u));                /* mid RX state */
    CHECK(!mod_load_ok(0x1F800u, 0x100u));                /* utility region */
    CHECK(!mod_load_ok(0x1D002u, 0x100u));                /* unaligned base */
    CHECK(mod_load_ok(0x1D000u, MOD_HDR));                /* header only */
    CHECK(!mod_load_ok(0x1D000u, MOD_HDR - 1));           /* shorter than a header */
    CHECK(!mod_load_ok(0x1FFFFF00u, 0x200u));             /* wraps */
    CHECK(!mod_load_ok(0x1CFF0u, 0x100u));                /* below the region */
}

/* Callable code: the module region, never RX state or utility. */
static void test_code_bounds(void)
{
    CHECK(!mod_code_ok(0x1D000u));                        /* the header word */
    CHECK(!mod_code_ok(MOD_LO + MOD_HDR - 1));
    CHECK(mod_code_ok(MOD_LO + MOD_HDR));                 /* first code byte */
    CHECK(mod_code_ok(0x1E7FFu));                         /* last byte of region */
    CHECK(!mod_code_ok(0x1E800u));                        /* RX state */
    CHECK(!mod_code_ok(0x1EF00u));
    CHECK(!mod_code_ok(UTIL_LO));
    CHECK(!mod_code_ok(0xFFF335D5u));                     /* stock flash */
}

/* Header sanity: both hooks inside the region, not just inside RAM. */
static void test_mod_check(void)
{
    struct ram_module h = { MOD_MAGIC, 3, 0x1D100, 0 };

    CHECK(mod_check(0x1D000, &h) == &h);
    h.tick = 0x1D200; CHECK(mod_check(0x1D000, &h) == &h);
    h.tick = 0x1E800; CHECK(mod_check(0x1D000, &h) == 0);   /* RX state hook */
    h.tick = 0x1F000; CHECK(mod_check(0x1D000, &h) == 0);
    h.tick = 0x1F800; CHECK(mod_check(0x1D000, &h) == 0);   /* utility */
    h.tick = 0x1C000; CHECK(mod_check(0x1D000, &h) == 0);   /* below the region */
    h.tick = 0;
    h.page = 0x1E7FC; CHECK(mod_check(0x1D000, &h) == &h);  /* last header-startable run */
    h.page = 0x1E800; CHECK(mod_check(0x1D000, &h) == 0);   /* RX state page hook */
    h.page = 0x1D100;
    CHECK(mod_check(0x1D002, &h) == 0);                     /* unaligned ptr */
    CHECK(mod_check(0x1C000, &h) == 0);                     /* outside the region */
    CHECK(mod_check(0x1E7F4, &h) == 0);                     /* header past MOD_HI */
    CHECK(mod_check(0x1E7F0, &h) == &h);                    /* last legal header */
    h.page = 0x1D008; CHECK(mod_check(0x1D000, &h) == 0);   /* inside the header */
    h.page = 0xFFF335D5; CHECK(mod_check(0x1D000, &h) == 0);
    h.page = 0; CHECK(mod_check(0x1D000, &h) == &h);        /* no hooks is fine */
    h.magic ^= 1; CHECK(mod_check(0x1D000, &h) == 0);
}

/* Stricter check: both hooks must also be inside the uploaded image. */
static void test_mod_check_in(void)
{
    const uint32_t at = 0x1D000, len = 0x100;
    struct ram_module h = { MOD_MAGIC, 3, 0x1D040, 0x1D080 };

    CHECK(mod_check_in(at, &h, at, len) == &h);
    h.page = 0x1D000; CHECK(mod_check_in(at, &h, at, len) == 0);   /* in the header */
    h.page = 0x1D0FF;   CHECK(mod_check_in(at, &h, at, len) == &h); /* last byte */
    h.page = 0x1D100;   CHECK(mod_check_in(at, &h, at, len) == 0);  /* one past the image */
    h.page = 0x1E000;   CHECK(mod_check_in(at, &h, at, len) == 0);  /* elsewhere in region */
    h.page = 0x1E800;   CHECK(mod_check_in(at, &h, at, len) == 0);  /* RX state */
    h.page = 0x1D040;
    h.tick = 0x1D200;   CHECK(mod_check_in(at, &h, at, len) == 0);  /* tick outside image */
    h.tick = 0x1D0A0;
    CHECK(mod_check_in(0x1D100, &h, at, len) == 0);                 /* ptr != at */
    CHECK(mod_check_in(at, &h, at, MOD_MAX + 1) == 0);              /* image too big */
    CHECK(mod_check_in(0x1E700, &h, 0x1E700, 0x104) == 0);          /* into RX state */
    /* The RX state is never a module image, however well-formed the header. */
    CHECK(mod_check_in(0x1E800, &h, 0x1E800, 0x100) == 0);
    CHECK(mod_check_in(0x1F800, &h, 0x1F800, 0x100) == 0);          /* utility */
}

/* Commands: call is region-limited; raw read/write stay general. */
static void test_commands(void)
{
    reset(); last_call = 0;
    send_cmd("C0001E7FF");
    CHECK(strcmp(reply(), "c0001E7FFABCDE7FF") == 0);
    CHECK(last_call == 0x1E7FF);
    last_call = 0;
    send_cmd("C0001E800");                    /* the RX state is not code */
    CHECK(strcmp(reply(), "eA") == 0);
    send_cmd("C0001F000");
    CHECK(strcmp(reply(), "eA") == 0);
    CHECK(last_call == 0);

    /* Raw write/read across the RX state: explicit low-level capability,
     * unchanged in v3 (nothing here is a module upload). */
    send_cmd("W0001E800CAFEBABE");
    CHECK(strcmp(reply(), "w0001E80004") == 0);
    CHECK(ram[0x1E800] == 0xCA && ram[0x1E803] == 0xBE);
    send_cmd("R0001E80004");
    CHECK(strcmp(reply(), "r0001E800CAFEBABE") == 0);
    send_cmd("W0001C1001234");                /* pool writes unchanged */
    CHECK(strcmp(reply(), "w0001C10002") == 0);
    send_cmd("WFFF00480AA");                  /* still never flash */
    CHECK(strcmp(reply(), "eA") == 0);
    CHECK(!dbg_may_write(0xFFF00000u, 1));
    CHECK(dbg_may_read(0xFFF00480u, 1));
}

/* v2 read/write limits are unchanged in v3: this is a layout version. */
static void test_limits_unchanged(void)
{
    reset();
    send_cmd("R0000100078");                  /* 120 bytes */
    CHECK(strlen(reply()) == 1 + 8 + 240);
    send_cmd("R0000100079");                  /* 121: refused */
    CHECK(strcmp(reply(), "eA") == 0);
    {
        char cmd[1 + 8 + 2 * 57 + 1] = "W0001C400";
        for (int i = 0; i < 56; i++) memcpy(cmd + 9 + 2 * i, "5A", 2);
        cmd[9 + 2 * 56] = 0;
        send_cmd(cmd);
        CHECK(strcmp(reply(), "w0001C40038") == 0);
    }
}

int main(void)
{
    test_profile();
    test_ping();
    test_load_bounds();
    test_code_bounds();
    test_mod_check();
    test_mod_check_in();
    test_commands();
    test_limits_unchanged();
    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    printf("dbg_core (integrated v3): all tests passed\n");
    return 0;
}
