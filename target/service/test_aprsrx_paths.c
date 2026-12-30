#include <assert.h>
#include <stdio.h>

#define INTEGRATED_BUILD
#define MODULE_NO_HEADER
#define APRSRX_MMIO_TEST
#include "../modules/aprsrx/aprsrx.c"

#define TSTRB_TEST 0x88170u
_Alignas(4) uint8_t aprsrx_test_mmio[0x90000];
uint8_t aprs_owner, aprs_channel;

/* Exercise the same producer snapshot and budgeted drain used by the
 * integrated coordinator. DMA counters and samples are supplied by MMIO. */
static void test_ring(void)
{
    volatile struct rxblk *b = BLK;
    REG32(D2 + 4) = RING_ADDR + 8u;
    REG32(D3 + 8) -= 4;
    RING[0] = 0xffff;
    assert(sampler_sample(0) == 1023);
    aprsrx_rx_step(1);
    assert(b->elapsed == 4 && b->ridx == 1 && b->widx == 4 && b->delivered == 1);
    aprsrx_rx_step(3);
    assert(b->ridx == 4 && b->delivered == 4 && b->max_backlog == 4);

    REG32(D3 + 8) -= RING_N - 6u;
    REG32(D2 + 4) = RING_ADDR + 2u * (RING_N - 2u);
    aprsrx_rx_step(4);
    assert(b->overruns == 1 && b->delivered == 4);
    REG32(D3 + 8) -= 4;
    REG32(D2 + 4) = RING_ADDR + 4u;
    aprsrx_rx_step(4);
    assert(b->ridx == 2 && b->widx == 2 && b->delivered == 8);
}

/* One pass on a ship channel: n samples through the ring, then the step. */
static unsigned tap_at;
static uint16_t tap_wave(unsigned t) { return (uint16_t)(180 + (int)(t * 7u % 41u) - 20); }
static void tap_pass(unsigned n, unsigned rssi)
{
    REG16(0x880A2u) = (uint16_t)rssi;
    for (unsigned i = 0; i < n; i++, tap_at++) RING[(BLK->ridx + i) % RING_N] = tap_wave(tap_at);
    REG32(D3 + 8) -= n;
    REG32(D2 + 4) = RING_ADDR + 2u * ((BLK->ridx + n) % RING_N);
    aprsrx_rx_step(256);
}
static unsigned tap_find_ship_channel(void)
{
    for (unsigned c = 0; c < 32; c++) if (aprs_ais((uint8_t)c)) return c;
    assert(!"no ship channel");
    return 0;
}
static void test_tap(void)
{
    aprs_owner = 0; aprs_channel = (uint8_t)tap_find_ship_channel();
    BLK->ctl = CTL_RUN;
    assert(aprsrx_rx_set(1) && sampling_fast);
    REG32(D2 + 4) = RING_ADDR + 2u * BLK->ridx;
    for (unsigned i = 0; i < 400; i++) tap_pass(34, 300 + i % 9);
    assert(TAP->addr && !TAP->ready && !TAP->id && REC->bias > 170 && REC->bias < 190 && (REC->floor16 >> 4) < 312);
    unsigned rise = tap_at;
    for (unsigned i = 0; i < 28; i++) tap_pass(34, 520);
    for (unsigned i = 0; i < 12; i++) tap_pass(34, 303);
    assert(TAP->ready && TAP->id == 1 && TAP->signal == 520 && !TAP->side);
    /* The recording is one unbroken run that starts well before the rise. */
    unsigned first = 0, found = 0;
    for (unsigned t = rise - AIS_TAP_PRE - 34; t < rise + 200 && !found; t++) {
        found = 1;
        for (unsigned i = 0; i < AIS_TAP_N && found; i++)
            found = REC->wave[(TAP->start + i) % AIS_TAP_N] == (uint8_t)(tap_wave(t + i) - REC->bias + 128);
        first = t;
    }
    assert(found && first + 300 < rise && first + AIS_TAP_N > rise + 700);
    /* Nothing overwrites a waiting burst; the next one is counted as missed. */
    uint8_t was = REC->wave[0]; unsigned pos = REC->pos;
    for (unsigned i = 0; i < 28; i++) tap_pass(34, 520);
    for (unsigned i = 0; i < 12; i++) tap_pass(34, 303);
    assert(TAP->missed == 1 && TAP->id == 1 && REC->wave[0] == was && REC->pos == pos);
    TAP->ready = 0;
    for (unsigned i = 0; i < 40; i++) tap_pass(34, 303);
    for (unsigned i = 0; i < 40; i++) tap_pass(34, 520);
    assert(TAP->ready && TAP->id == 2);
    /* A steady carrier records once, not over and over. */
    TAP->ready = 0;
    for (unsigned i = 0; i < 500; i++) tap_pass(34, 520);
    assert(!TAP->ready && TAP->id == 2);
    /* Leaving the ship channel hands the frame slots back empty, with or without a sampler restart. */
    aprs_channel = APRS_SOUND_UHF;
    assert(!aprs_ais(aprs_channel));
    aprsrx_rx_step(0);
    assert(!TAP->addr && !TAP->ready);
    for (unsigned i = 0; i < sizeof D.slot; i++) assert(!((uint8_t *)D.slot)[i]);
    aprs_owner = APRS_NONE;
    assert(aprsrx_rx_set(0));
}

#ifdef DMR_CAPTURE
static void test_dmr(void)
{
    volatile struct rxblk *b = BLK;
    aprs_owner = 0;
    aprs_channel = 5;
    assert(aprs_dmr(aprs_channel) && !aprs_tx_allowed(aprs_channel));
    assert(aprs_frequency(aprs_channel) == 440725000 && !aprs_fast(aprs_channel));
    assert(aprsrx_rx_set(1) && !sampling_fast);
    b->ridx = ridx;
    uint32_t frames = b->frames_addr, count = b->cap_count, wr = b->wr;
    for (unsigned i=0; i<40; ++i) tap_pass(40, 300);
    assert(b->cap_state == DMR_IDLE && !b->frames_addr && b->cap_addr == frames);
    assert(!TAP->addr && !TAP->ready);
    b->cap_thr = DMR_REQUEST;
    unsigned first = tap_at;
    for (unsigned i=0; i<80; ++i) tap_pass(37, 300);
    assert(b->cap_state == DMR_READY && b->cap_count == count+1 && !b->cap_thr);
    assert(b->cap_pos == DMR_SAMPLES && !b->frames_addr && b->wr == wr);
    for (unsigned i=0; i<DMR_SAMPLES; ++i)
        assert(((uint8_t *)D.slot)[i] == tap_wave(first+i) - b->cap_trig_env + 128);
    b->cap_thr = DMR_REQUEST;
    tap_pass(75, 300);
    assert(b->cap_pos == 75 && b->cap_state == DMR_RECORDING);
    tap_pass(RING_N, 300);
    assert(!b->cap_addr && b->cap_count == count+1 && b->frames_addr == frames);
    tap_pass(20, 300);
    assert(b->cap_state == DMR_IDLE && !b->cap_pos);
    b->cap_thr = DMR_REQUEST;
    tap_pass(33, 300);
    assert(b->cap_pos == 33);
    assert(aprsrx_rx_set(0));
    assert(!b->cap_addr && b->cap_state == CAP_UNBUILT && b->frames_addr == frames);
    for (unsigned i=0; i<sizeof D.slot; ++i) assert(!((uint8_t *)D.slot)[i]);
    aprs_channel = APRS_NA;
    assert(aprsrx_rx_set(1));
    aprsrx_rx_step(0);
    assert(b->frames_addr == frames && !b->cap_addr);
    assert(aprsrx_rx_set(0));
}
#endif

int main(void)
{
    aprsrx_init();
    aprs_owner = APRS_NONE;
    assert(aprsrx_rx_set(0) && !aprsrx_rx_set(1));
    assert(!REG16(CMSTR1));

    /* A uses the established AN11 path and 1200-baud sample clock. */
    aprs_owner = 0;
    assert(aprsrx_rx_set(1));
    assert(REG32(D2) == AD2_ADDRD && REG32(D3 + 4) == AD2_ADCSR);
    assert(REG32(D2C) == 0x70bu && BLK->adcsr == 0xe3u);
    assert(REG8(ISELR100) == 2 && REG8(IER0C) == 0x10u);
    assert(REG16(CMCOR2) == 639u);

    test_ring();

    /* Changing owner before stopping must still release the old ADC route. */
    aprs_owner = 1;
    aprs_channel = APRS_SOUND_UHF;
    assert(aprsrx_rx_set(0));
    assert(!REG8(ISELR100) && !REG8(IER0C));

    /* A conflicting ADI0 owner or stock ADC mode is left alone. */
    REG8(ISELR098) = 1;
    assert(!aprsrx_rx_available(1) && !aprsrx_rx_set(1));
    assert(REG8(ISELR098) == 1u && !REG16(CMSTR1));
    REG8(ISELR098) = 0;
    REG8(AD0_ADCSR + 1) = 0x25;
    assert(!aprsrx_rx_available(1) && !aprsrx_rx_set(1));
    assert(REG8(AD0_ADCSR + 1) == 0x25);

    REG8(AD0_ADCSR + 1) = 4;  /* software-start, single conversion */
    REG8(0x87344u) = 1;      /* ADI0 must never reach the CPU */
    assert(!aprsrx_rx_available(1) && !aprsrx_rx_set(1));
    assert(REG8(0x87344u) == 1);
    REG8(0x87344u) = 0;
    REG8(AD0_ADCSR) = 0x82;   /* remember stock channel AN2 */
    assert(aprsrx_rx_available(1) && aprsrx_rx_set(1));
    assert(REG32(D2) == AD0_ADDRA && REG32(D3 + 4) == AD0_ADCSR);
    assert(REG32(D2C) == 0x709u && BLK->adcsr == 0xe0u);
    assert(REG8(ISELR098) == 2 && REG8(IER0C) == 0x04u);
    assert(REG16(CMCOR2) == 159u);
    REG8(AD0_ADCSR) = BLK->adcsr;    /* simulated start in flight */
    REG8(IER0C) |= 0x10u;           /* unrelated interrupt must survive */
    aprs_owner = APRS_NONE;
    assert(aprsrx_rx_set(0));
    assert(!REG8(ISELR098) && REG8(IER0C) == 0x10u);
    assert(REG8(AD0_ADCSR) == 0x82u && REG8(AD0_ADCSR + 1u) == 4u);
    assert(!REG16(CMSTR1) && !REG8(D2C + 7) && !REG8(D3C + 7));
    REG8(IER0C) = 0;  /* release the simulated unrelated ADI2 owner */
    for (unsigned side = 0; side < 2; ++side) {
        aprs_owner = side;
        assert(aprsrx_rx_set(1));
        sampler_active = sampling_band = ad0_idle_channel = 0;
        aprs_owner = APRS_NONE;
        /* Never seize a running timer or a foreign DMA source. */
        assert(!aprsrx_rx_set(0));
        REG16(CMSTR1) = 2;
        REG32(D3)++;
        assert(!aprsrx_rx_set(0));
        assert(REG8(D2C + 7) && REG8(D3C + 7) && REG8(ISELR030) == 2);
        REG32(D3)--;
        if (side) {
            inited = 0;
            aprsrx_init();
            assert(hw_stopped());
        }
        assert(aprsrx_rx_set(0));
        assert(!REG8(adc_route(side)) && !REG8(ISELR030));
        assert(REG16(CMSTR1) == 2 && !REG8(D2C + 7) && !REG8(D3C + 7));
        REG16(CMSTR1) = 0;
    }
    /* Stock's stopped tone squelch leaves TPU9 counting: that must not keep the receiver off.
     * Its interrupt being on must. */
    aprs_owner = 0;
    BLK->ctl = CTL_RUN; BLK->state = ST_OFF;
    REG8(TSTRB_TEST) = 0x3f; REG8(IER13) = 0x10;
    tick();
    assert(BLK->state == ST_BUSY && !sampler_active);
    REG8(IER13) = 0;
    tick();
    assert(BLK->state == ST_RUN && sampler_active);
    REG8(IER13) = 0x10;
    tick();
    assert(BLK->state == ST_BUSY && !sampler_active);
    REG8(IER13) = 0;
    BLK->ctl = CTL_STOP; aprs_owner = APRS_NONE;
    assert(aprsrx_rx_set(0));
    test_tap();
#ifdef DMR_CAPTURE
    test_dmr();
#endif
    puts("APRS sampler paths: A/B DMA, clocks, ownership, busy ADC, stock tone timer, stop and AIS recording passed");
    return 0;
}
