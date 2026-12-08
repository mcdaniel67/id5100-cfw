#include <assert.h>
#include <stdio.h>
#include <string.h>
#define SERVICE_CLOCK_HOST_TEST
#include "clock.c"
uint8_t clock_test_ram[0x90000] __attribute__((aligned(16)));
unsigned clock_test_vector_ok;
unsigned clock_test_resets;
static void reset(void)
{
    memset(clock_test_ram, 0, sizeof clock_test_ram);
    clock_test_vector_ok = 1;
    R32(POOL_ARM) = POOL_MAGIC;
    R32(MSTPCRA) = MSTPA15 | (1u << 14); /* RX unit 1 must be preserved */
    R16(CMCR0) = 0x80; R16(CMCOR0) = 0xffff;
    clock_test_resets = 0;
}
static void irqs(unsigned n) { while (n--) aprs_clock_irq(); }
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
    /* Dead-man: unkeyed gaps only record; keyed fires at APRS_DEADMAN_TICKS. */
    reset(); assert(aprs_clock_start());
    irqs(500); assert(!clock_test_resets && STATE->max_gap == 500 && !STATE->max_keyed_gap);
    aprs_clock_heartbeat(); assert(STATE->since_heartbeat == 0 && STATE->max_gap == 500);
    R8(TXPATH) = 0xc0;
    irqs(APRS_DEADMAN_TICKS - 1); assert(!clock_test_resets);
    aprs_clock_heartbeat(); irqs(APRS_DEADMAN_TICKS - 1);  /* passes keep it quiet */
    assert(!clock_test_resets && STATE->max_keyed_gap == APRS_DEADMAN_TICKS - 1);
    irqs(1); assert(clock_test_resets == 1 && STATE->max_keyed_gap == APRS_DEADMAN_TICKS);
    reset(); assert(aprs_clock_start());
    R8(TXPATH) = 0x40; irqs(APRS_DEADMAN_TICKS); assert(!clock_test_resets); /* bit 7 only */
    R8(TXSEQ) = 3; irqs(1); assert(clock_test_resets == 1);  /* sequencer stepping counts */
    reset(); assert(aprs_clock_start()); R8(TXPATH) = 0x80;
    R32(POOL_ARM) = 0; irqs(200); assert(!clock_test_resets);  /* gate down: inert */
    R32(POOL_ARM) = POOL_MAGIC; aprs_clock_stop(); irqs(200); assert(!clock_test_resets);
    reset(); assert(aprs_clock_start()); STATE->since_heartbeat = 0xfffe;
    irqs(3); assert(STATE->since_heartbeat == 0xffff);        /* saturates */
    reset(); STATE->since_heartbeat = 7; aprs_clock_heartbeat();
    assert(STATE->since_heartbeat == 7);                       /* no clock: no write */
    reset(); STATE->max_gap = 9; assert(aprs_clock_start() && !STATE->max_gap);
    puts("clock: dead-man fires only keyed after 1 s without a pass; diagnostics passed");
    puts("clock: boot/vector/ownership gates, 100 Hz setup, wrap, validity and RX-safe stop passed");
    return 0;
}
