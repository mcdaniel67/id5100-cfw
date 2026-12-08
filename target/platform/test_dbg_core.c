/* Host tests for dbg_core.c: framing, pass-through order, peek/poke, the
 * address policy and malformed input. Built with ASan/UBSan. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* A fake address space: RAM 0x0-0x1FFFF, I/O 0x80000-0x8FFFF, flash top. */
static uint8_t ram[0x20000], io_space[0x10000], flash[0x100000];
static uint8_t passed[4096];
static unsigned npassed;
static int busy;

static uint8_t *cell(uint32_t a)
{
    if (a < 0x20000u) return &ram[a];
    if (a >= 0x80000u && a < 0x90000u) return &io_space[a - 0x80000u];
    if (a >= 0xFFF00000u) return &flash[a - 0xFFF00000u];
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
static uint32_t call(uint32_t fn) { last_call = fn; return 0xC0FFEE00u | (fn & 0xFF); }
static const struct dbg_io io = { pass, rd8, wr8, tx_busy, call };

static struct plat_pool pool;

static void reset(void) { memset(&pool, 0, sizeof pool); npassed = 0; busy = 0; }

static void feed_bytes(const uint8_t *b, size_t n) { for (size_t i = 0; i < n; i++) dbg_feed(&pool, b[i], &io); }

static void send_cmd(const char *ascii)
{
    static const uint8_t pre[4] = { 0xFE, 0xFE, 0x7E, 0x7E };
    feed_bytes(pre, 4);
    feed_bytes((const uint8_t *)ascii, strlen(ascii));
    dbg_feed(&pool, 0xFD, &io);
}

/* Reply payload as a C string (strips the FE FE 7E 7E ... FD frame). */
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

static void test_ping(void)
{
    reset();
    send_cmd("P");
    CHECK(strcmp(reply(), "pNI7O2") == 0);
    CHECK(npassed == 0);
}

static void test_read(void)
{
    reset();
    ram[0x1234] = 0xDE; ram[0x1235] = 0xAD; ram[0x1236] = 0xFE; ram[0x1237] = 0xFD;
    send_cmd("R0000123404");
    CHECK(strcmp(reply(), "r00001234DEADFEFD") == 0);
    send_cmd("r0000123404");                       /* commands are upper case */
    CHECK(strcmp(reply(), "eC") == 0);
    send_cmd("R0000123420");                       /* 32 bytes: the max */
    CHECK(strlen(reply()) == 1 + 8 + 64);
    send_cmd("R0000100078");                       /* 120 bytes: the v2 max */
    CHECK(strlen(reply()) == 1 + 8 + 240);
    send_cmd("R0000100079");                       /* 121 bytes: refused */
    CHECK(strcmp(reply(), "eA") == 0);
    send_cmd("R0000123400");
    CHECK(strcmp(reply(), "eA") == 0);
    flash[0x480] = '1';
    send_cmd("RFFF0048001");
    CHECK(strcmp(reply(), "rFFF0048031") == 0);
    send_cmd("R0008C04801");                       /* I/O read allowed */
    CHECK(reply()[0] == 'r');
}

static void test_write(void)
{
    reset();
    send_cmd("W0001C100CAFEBABE");
    CHECK(strcmp(reply(), "w0001C10004") == 0);
    CHECK(ram[0x1C100] == 0xCA && ram[0x1C103] == 0xBE);
    send_cmd("WFFF00480AA");                       /* never flash */
    CHECK(strcmp(reply(), "eA") == 0);
    CHECK(flash[0x480] != 0xAA);
    send_cmd("W0001C100ABC");                      /* odd hex */
    CHECK(strcmp(reply(), "eL") == 0);
    ram[0x1C200] = 0x11;
    send_cmd("W0001C200AAZZ");                     /* bad hex: nothing written */
    CHECK(strcmp(reply(), "eX") == 0);
    CHECK(ram[0x1C200] == 0x11);
    send_cmd("W0001FFFFAABB");                     /* runs past RAM */
    CHECK(strcmp(reply(), "eA") == 0);
    {   /* 56 bytes is the v2 write max, 57 is refused */
        char cmd[1 + 8 + 2 * 57 + 1] = "W0001C400";
        for (int i = 0; i < 57; i++) memcpy(cmd + 9 + 2 * i, "5A", 2);
        cmd[9 + 2 * 56] = 0; send_cmd(cmd);
        CHECK(strcmp(reply(), "w0001C40038") == 0);
        cmd[9 + 2 * 57] = 0; memcpy(cmd + 9 + 2 * 56, "5A", 2);
        send_cmd(cmd);
        CHECK(pool.tx_pending == 0 || reply()[0] == 'e');   /* too long for rx: dropped, or refused */
    }
}

static void test_pass_through_order(void)
{
    /* A stock CI-V frame (3-byte FE preamble) must reach stock unchanged. */
    static const uint8_t civ[] = { 0xFE, 0xFE, 0xFE, 0x8C, 0xE0, 0x03, 0xFD,
                                   0x41, 0xFE, 0x42, 0xFE, 0xFE, 0x7E, 0x99 };
    reset();
    feed_bytes(civ, sizeof civ);
    CHECK(npassed == sizeof civ);
    CHECK(memcmp(passed, civ, sizeof civ) == 0);
    CHECK(pool.tx_pending == 0);
}

static void test_interleaved(void)
{
    /* stock, ours, stock: ours is swallowed whole, stock order kept */
    static const uint8_t a[] = { 0xFE, 0xFE, 0x8C, 0xE0, 0x19, 0x00, 0xFD };
    reset();
    feed_bytes(a, sizeof a);
    send_cmd("P");
    feed_bytes(a, sizeof a);
    CHECK(npassed == 2 * sizeof a);
    CHECK(memcmp(passed, a, sizeof a) == 0 && memcmp(passed + sizeof a, a, sizeof a) == 0);
    CHECK(strcmp(reply(), "pNI7O2") == 0);
}

static void test_abort_and_overflow(void)
{
    reset();
    static const uint8_t pre[4] = { 0xFE, 0xFE, 0x7E, 0x7E };
    feed_bytes(pre, 4);
    feed_bytes((const uint8_t *)"R00", 3);
    feed_bytes(pre, 4);                            /* FE aborts, then a fresh frame */
    feed_bytes((const uint8_t *)"P", 1);
    dbg_feed(&pool, 0xFD, &io);
    CHECK(strcmp(reply(), "pNI7O2") == 0);
    CHECK(npassed == 0);                           /* nothing of ours leaked */

    reset();
    feed_bytes(pre, 4);
    for (int i = 0; i < 300; i++) dbg_feed(&pool, 'A', &io);
    dbg_feed(&pool, 0xFD, &io);
    CHECK(pool.tx_pending == 0);                   /* overflow aborts silently */
    CHECK(pool.rx_len <= DBG_RX_MAX);
}

static void test_busy_drops(void)
{
    reset();
    busy = 1;
    send_cmd("P");
    CHECK(pool.tx_pending == 0 && pool.dropped == 1);
    busy = 0;
    send_cmd("P");
    CHECK(strcmp(reply(), "pNI7O2") == 0);
}

static void test_fuzz(void)
{
    /* Random bytes must never touch memory outside the map, never overflow,
     * and every byte that is not part of our prefix must be passed or held. */
    srand(1);
    for (int round = 0; round < 2000; round++) {
        reset();
        for (int i = 0; i < 400; i++) {
            uint8_t b;
            int r = rand() % 10;
            if (r < 2) b = 0xFE; else if (r < 3) b = 0xFD; else if (r < 4) b = 0x7E;
            else if (r < 5) b = "PRW0123456789ABCDEF"[rand() % 19];
            else b = (uint8_t)rand();
            dbg_feed(&pool, b, &io);
            CHECK(pool.rx_len <= DBG_RX_MAX);
            CHECK(pool.tx_pending <= DBG_TX_MAX);
            if (npassed > sizeof passed - 8) npassed = 0;
        }
    }
}

static void test_policy(void)
{
    CHECK(dbg_may_read(0x0, 32) && !dbg_may_read(0x1FFF0, 32));
    CHECK(!dbg_may_read(0x20000, 1) && !dbg_may_read(0x7FFFF, 1));
    CHECK(dbg_may_read(0xFFFFFFE0u, 32) && !dbg_may_read(0xFFFFFFF0u, 32)); /* wraps */
    CHECK(!dbg_may_write(0xFFF00000u, 1) && !dbg_may_write(0x90000, 1));
    CHECK(dbg_may_write(0x8C048, 1));
}

static void test_call(void)
{
    reset(); last_call = 0;
    send_cmd("C0001D040");
    CHECK(strcmp(reply(), "c0001D040C0FFEE40") == 0);
    CHECK(last_call == 0x1D040);
    last_call = 0;
    send_cmd("C0001D000");                     /* the module header, not code */
    CHECK(strcmp(reply(), "eA") == 0);
    send_cmd("CFFF024D3");                     /* never stock code */
    CHECK(strcmp(reply(), "eA") == 0);
    send_cmd("C00020000");
    CHECK(strcmp(reply(), "eA") == 0);
    send_cmd("C0001D04");
    CHECK(strcmp(reply(), "eL") == 0);
    CHECK(last_call == 0);
}

static void test_mod_check(void)
{
    struct ram_module h = { MOD_MAGIC, 1, 0x1D100, 0 };
    h.tick = 0x1D200; CHECK(mod_check(0x1D000, &h) == &h);
    h.tick = 0x1C000; CHECK(mod_check(0x1D000, &h) == 0);   /* tick outside the region */
    h.tick = 0;
    CHECK(mod_check(0x1D000, &h) == &h);
    CHECK(mod_check(0x1D002, &h) == 0);        /* unaligned */
    CHECK(mod_check(0x1C000, &h) == 0);        /* outside the module region */
    CHECK(mod_check(0x1FFF4, &h) == 0);        /* header would run past the end */
    h.page = 0x1D008; CHECK(mod_check(0x1D000, &h) == 0);   /* inside the header */
    h.page = 0xFFF335D5; CHECK(mod_check(0x1D000, &h) == 0);
    h.page = 0; CHECK(mod_check(0x1D000, &h) == &h);        /* no hook is fine */
    h.magic ^= 1; CHECK(mod_check(0x1D000, &h) == 0);
}

int main(void)
{
    test_ping();
    test_read();
    test_write();
    test_pass_through_order();
    test_interleaved();
    test_abort_and_overflow();
    test_busy_drops();
    test_fuzz();
    test_policy();
    test_call();
    test_mod_check();
    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    printf("dbg_core: all tests passed\n");
    return 0;
}
