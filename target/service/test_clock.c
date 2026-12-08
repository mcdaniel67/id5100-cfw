#include <assert.h>
#include <stdio.h>
#include <string.h>
#define SERVICE_CLOCK_HOST_TEST
#include "clock.c"
uint8_t clock_test_ram[0x90000] __attribute__((aligned(16)));
unsigned clock_test_vector_ok;
static void reset(void)
{
    memset(clock_test_ram, 0, sizeof clock_test_ram);
    clock_test_vector_ok = 1;
    R32(POOL_ARM) = POOL_MAGIC;
    R32(MSTPCRA) = MSTPA15 | (1u << 14); /* RX unit 1 must be preserved */
    R16(CMCR0) = 0x80; R16(CMCOR0) = 0xffff;
}
int main(void)
{
    uint32_t now = 42, saved;
    reset(); R32(POOL_ARM) = 0;
    assert(!aprs_clock_start() && R16(CMCR0) == 0x80);
    reset(); clock_test_vector_ok = 0;
    assert(!aprs_clock_start() && R16(CMCR0) == 0x80);
    reset(); R16(CMSTR0) = 2;
    assert(!aprs_clock_start() && R16(CMCR0) == 0x80);
    reset(); R8(IER03) = 0x10;
    assert(!aprs_clock_start() && R16(CMCR0) == 0x80);

    reset(); R8(IER03) = 0x40; /* RX's CMI2 enable shares this register */
    assert(aprs_clock_start());
    assert(R16(CMCR0) == 0xc3 && R16(CMCOR0) == 959);
    assert(R8(IER03) == 0x50 && R32(MSTPCRA) == (1u << 14));
    assert(aprs_clock_read(&now) && now == 0);
    aprs_clock_irq(); aprs_clock_irq();
    assert(aprs_clock_read(&now) && now == 20);
    STATE->ms = UINT32_MAX - 4u;
    aprs_clock_irq();
    assert(aprs_clock_read(&now) && now == 5);
    saved = STATE->ms;
    R32(POOL_ARM) = 0; aprs_clock_irq();
    assert(STATE->ms == saved && !aprs_clock_read(&now));
    R32(POOL_ARM) = POOL_MAGIC;
    R16(CMCOR0) = 100; assert(!aprs_clock_read(&now));
    R16(CMCOR0) = 959;
    R32(MSTPCRA) &= ~(1u << 14); /* RX has since started: stop must preserve it */
    aprs_clock_stop();
    assert(!aprs_clock_read(&now));
    assert(R16(CMCR0) == 0x80 && R16(CMCOR0) == 0xffff && R8(IER03) == 0x40);
    assert(R32(MSTPCRA) == MSTPA15);

    reset(); assert(aprs_clock_start());
    R16(CMSTR0) |= 2; /* future CMT1 owner */
    aprs_clock_stop();
    assert(R16(CMSTR0) == 2 && !(R32(MSTPCRA) & MSTPA15));
    reset(); R32(MSTPCRA) &= ~MSTPA15;
    assert(aprs_clock_start()); aprs_clock_stop();
    assert(!(R32(MSTPCRA) & MSTPA15));
    reset(); R16(CMCR0) = 0; R16(CMCOR0) = 0;
    R8(IER03) = 0x50; R8(IPR04) = PRIORITY; /* observed warm-reboot residue */
    assert(aprs_clock_start());
    assert(R8(IER03) == 0x50 && R8(IPR04) == PRIORITY);
    reset(); R16(CMCR0) = 0; R16(CMCOR0) = 0;
    R8(IER03) = 0x10; R8(IPR04) = 3; /* a different owner must still refuse */
    assert(!aprs_clock_start() && R8(IPR04) == 3);
    reset(); R16(CMCR0) = 0; R16(CMCOR0) = 0; R16(CMCR1) = 0x40;
    R8(IER03) = 0x10; R8(IPR04) = PRIORITY;
    assert(!aprs_clock_start() && R8(IER03) == 0x10 && R8(IPR04) == PRIORITY);
    puts("clock: boot/vector/ownership gates, 100 Hz setup, wrap, validity and RX-safe stop passed");
    return 0;
}
