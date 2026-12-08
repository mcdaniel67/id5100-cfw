/* Host test: hangtest guards and release paths (no hardware). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "hangtest/hangtest.c"

static void put32(uint32_t a, uint32_t v)
{
    host_ram[a] = (uint8_t)(v >> 24); host_ram[a + 1] = (uint8_t)(v >> 16);
    host_ram[a + 2] = (uint8_t)(v >> 8); host_ram[a + 3] = (uint8_t)v;
}

static void reset(void)
{
    memset(host_ram, 0, sizeof host_ram);
    memset((void *)&hangtest_result, 0, sizeof hangtest_result);
    host_passes = 0; host_spun = 0; host_requests[0] = host_requests[1] = 0;
    state = ST_IDLE; hangtest_cmd = 0; hangtest_unlock = 0; hangtest_spin_units = 16;
    put32(A_STATUS, RUN1_MAGIC);                 /* service present, disarmed, idle */
}

static void run(unsigned passes) { while (passes--) { host_passes++; tick(); } }
static void cmd(uint8_t c, uint8_t unlock) { hangtest_unlock = unlock; hangtest_cmd = c; run(1); }

int main(void)
{
    assert(sizeof hangtest_result == 20);         /* tools/hang_bench.py RESULT */
    reset(); cmd(1, 0);
    assert(hangtest_result.outcome == OUT_SPUN && host_spun == 16 && !host_requests[1]);

    reset(); hangtest_spin_units = 0; cmd(1, 0);
    assert(hangtest_result.outcome == OUT_BAD_UNITS && !host_spun);
    reset(); hangtest_spin_units = SPIN_MAX_UNITS + 1; cmd(2, UNLOCK);
    assert(hangtest_result.outcome == OUT_BAD_UNITS && !host_requests[1]);

    reset(); cmd(2, 0);                           /* no unlock: never keys */
    assert(hangtest_result.outcome == OUT_LOCKED && !host_requests[1]);

    reset(); put32(A_STATUS + 8u, 123); cmd(2, UNLOCK);   /* APRS armed */
    assert(hangtest_result.outcome == OUT_SERVICE && !host_requests[1]);
    reset(); host_ram[A_STATUS + 28u] = 3; cmd(2, UNLOCK); /* runner streaming */
    assert(hangtest_result.outcome == OUT_SERVICE && !host_requests[1]);
    reset(); put32(A_STATUS, 0); cmd(2, UNLOCK);          /* no service */
    assert(hangtest_result.outcome == OUT_SERVICE && !host_requests[1]);

    reset(); host_ram[A_TXREQ] = 0x02; cmd(2, UNLOCK);    /* voice PTT active */
    assert(hangtest_result.outcome == OUT_STOCK_BUSY && !host_requests[1]);
    reset(); host_ram[A_SEQ] = 2; cmd(2, UNLOCK);
    assert(hangtest_result.outcome == OUT_STOCK_BUSY && !host_requests[1]);

    reset(); cmd(2, UNLOCK);                      /* never keys: released at 1 s */
    assert(host_requests[1] == 1 && state == ST_KEYING);
    run(KEY_TIMEOUT);
    assert(host_requests[1] == KEY_TIMEOUT + 1);  /* asserted every pass */
    assert(state == ST_RELEASE && host_requests[0] == 1 && !host_spun);
    run(1); assert(hangtest_result.outcome == OUT_KEY_TIMEOUT);

    reset(); cmd(2, UNLOCK);                      /* keyed hang: settle, spin, release */
    host_ram[A_TXPATH] = 0xC0; run(1);
    assert(state == ST_KEYING);                   /* 65C bit 7 missing: not keyed yet */
    host_ram[A_PREP] = 0x80; host_ram[A_KEYED0] = 0x80;
    run(1); assert(state == ST_SETTLE && !host_spun);
    run(SETTLE);
    assert(state == ST_RELEASE && host_spun == 16 && host_requests[0] == 1);
    assert(hangtest_result.txpath_after == 0xC0 && hangtest_result.keyed_after == 1);
    run(10); assert(host_requests[0] == 11);      /* keeps releasing while keyed */
    host_ram[A_TXPATH] = 0; run(1);
    assert(hangtest_result.outcome == OUT_KEYED_SPUN && state == ST_IDLE);

    reset(); cmd(2, UNLOCK); host_ram[A_TXPATH] = 0xC0; host_ram[A_PREP] = 0x80;
    run(1); run(SETTLE); run(RELEASE_MAX + 1);    /* stock never lets go */
    assert(hangtest_result.outcome == OUT_STUCK && state == ST_IDLE);

    reset(); cmd(2, UNLOCK); host_ram[A_TXPATH] = 0xC0; host_ram[A_PREP] = 0x80; run(1);
    cmd(3, 0);                                    /* manual release mid-settle */
    assert(state == ST_RELEASE && host_requests[0] == 1 && !host_spun);
    host_ram[A_TXPATH] = 0; run(1);
    assert(hangtest_result.outcome == OUT_RELEASED);

    reset(); cmd(2, UNLOCK); host_ram[A_TXPATH] = 0xC0; host_ram[A_PREP] = 0x80;
    run(FAILSAFE + 2);                            /* never spins: failsafe releases */
    assert(host_requests[0] >= 1);

    reset(); cmd(2, UNLOCK); host_ram[A_TXPATH] = 0xC0; host_ram[A_PREP] = 0x80; run(1);
    cmd(1, 0);                                    /* busy: a second command is ignored */
    assert(state == ST_SETTLE && !host_spun);

    reset(); cmd(1, UNLOCK); cmd(2, 0);           /* unlock is single-use */
    assert(hangtest_result.outcome == OUT_LOCKED);

    puts("hangtest: guards, key timeout, keyed spin and release passed");
    return 0;
}
