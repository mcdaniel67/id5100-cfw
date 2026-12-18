#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../rx_target.c"
#include "../beacon_run.c"

unsigned char beacon_test_ram[0x90000] __attribute__((aligned(16)));
static unsigned stock_calls, starts, stops;
void beacon_test_stock_isr(void) { ++stock_calls; }
uint8_t beacon_test_band(void) { return 0; }
void beacon_test_tone_start(uint8_t id)
{
    ++starts;
    TONE_ID = id;
    TONE_DMA_MARKER = 1;
    DACR = 0x80;
    TPU3_TGRA = APRS_TPU3_STOCK_TGRA;
    TPU8_TGRA = APRS_TPU8_STOCK_TGRA;
}
void beacon_test_tone_stop(void) { ++stops; TONE_ID = 0x30; }
static void test_source(struct aprs_call *call)
{
    unsigned i;
    for (i = 0; i < sizeof *call; ++i) ((uint8_t *)call)[i] = 0;
    memcpy(call->call, "N7TST", 5);
    call->ssid = 7;
}
static void test_config(struct aprs_config *config)
{
    aprs_config_default(config);
    test_source(&config->source);
}
static void reset(void)
{
    struct aprs_settings *settings;
    memset(beacon_test_ram, 0, sizeof beacon_test_ram);
    stock_calls = starts = stops = 0;
    aprs_beacon_reset();
    aprs_settings_init();
    settings = aprs_settings_state();
    test_source(&settings->active.packet.source);
    settings->draft = settings->active;
    MMIO32(0x1c000) = 0x4e49374f;
    TONE_ID = 0x30;
}
static void test_keyed(void) { TX_PATH_STATE = 0xc0; MMIO8(0x65c) = 0xc0; }
/* The RAM API record is what a module addresses this build through. */
static void api_record(void)
{
    const struct beacon_api *api = (const struct beacon_api *)&MMIO8(BEACON_API_ADDR);
    assert(api->magic == BEACON_API_MAGIC && api->rev == BEACON_API_REV);
    assert(api->fixed_begin && api->abort && api->ready && api->begin);
    assert(api->fixed_begin == (uint32_t)(uintptr_t)&aprs_fixed_begin);
    assert(api->ready == (uint32_t)(uintptr_t)&aprs_dynamic_ready);
    assert(api->begin == (uint32_t)(uintptr_t)&aprs_dynamic_begin);
    assert(api->abort == (uint32_t)(uintptr_t)&aprs_fixed_abort);
    assert(api->flags & BEACON_API_DYNAMIC);
}
static void arm(void)
{
    test_keyed();
    BEACON_COMMAND = 0xa5;
    aprs_ptt_poc_step();
    assert(APRS_STATE->active && APRS_STATE->lifecycle_phase == APRS_POC_STREAM);
    assert(!BEACON_COMMAND && starts == 1);
}
static void stage_test_packet(void)
{
    struct aprs_input input={3,2,1,0,48,{12,0x87,0x00,'N',123,0xb2,0x66,'W',0,0,0xf,0x32},{0}};
    struct aprs_config config;
    struct aprs_packet packet;
    unsigned i;
    test_config(&config);
    assert(aprs_packet_build(&input,&config,&packet));
    for(i=0;i<12;++i) MMIO8(0x13b8a+i)=input.record[i];
    MMIO8(0x13909)=3; MMIO8(0x13b7e)=2; MMIO8(0x13b7f)=1;
    MMIO8(0x13b80)=0; MMIO8(0x13b81)=48;
    for(i=0;i<sizeof input;++i) ((volatile uint8_t *)&PACKET_SLOT->input)[i]=((uint8_t *)&input)[i];
    for(i=0;i<packet.frame_len;++i) MMIO8(APRS_SLOT_FRAME+i)=packet.frame[i];
    for(i=0;i<(packet.symbol_count+7u)/8u;++i) MMIO8(APRS_SLOT_PACKED+i)=packet.packed[i];
    PACKET_SLOT->symbols=packet.symbol_count;
    PACKET_SLOT->frame_len=(uint8_t)packet.frame_len;
    PACKET_SLOT->manual=0; PACKET_SLOT->manual_policy=0;
    PACKET_SLOT->staged_pass=MMIO32(0x1c300);
    {
        uint16_t crc=aprs_crc16(packet.packed,(packet.symbol_count+7u)/8u);
        PACKET_SLOT->checksum_hi=(uint8_t)(crc>>8); PACKET_SLOT->checksum_lo=(uint8_t)crc;
    }
    PACKET_SLOT->magic=APRS_SLOT_MAGIC;
}
static void dynamic_tests(void)
{
    unsigned i,count;
    reset(); stage_test_packet(); assert(packet_ready(1)); assert(aprs_dynamic_ready());
    assert(aprs_dynamic_begin(0));
    assert(APRS_STATE->active && (APRS_STATE->band&0x80) &&
           APRS_STATE->symbol_count==PACKET_SLOT->symbols);
    aprs_fixed_abort();
    reset(); stage_test_packet(); MMIO8(APRS_SLOT_PACKED)^=1;
    assert(!aprs_dynamic_ready());
    assert(!aprs_dynamic_begin(0) && !APRS_STATE->active);
    /* The age pair advances on its own; the frame stays usable while the
     * position container and the provenance are unchanged. */
    reset(); stage_test_packet(); MMIO8(0x13b80)^=1; assert(packet_ready(1));
    stage_test_packet(); MMIO8(0x13b8a)^=1; assert(!packet_ready(1));
    stage_test_packet(); MMIO8(0x13909)=1; assert(!packet_ready(1));
    reset(); stage_test_packet(); assert(packet_ready(1));
    MMIO32(0x1c300)=33901; assert(!packet_ready(1));
    MMIO32(0x1c300)=0; MMIO8(0x13b8a)=46; assert(!packet_ready(1));
    stage_test_packet(); MMIO8(APRS_SLOT_PACKED)^=1; assert(!packet_ready(1));
    stage_test_packet(); MMIO8(APRS_SLOT_FRAME+25)^=1; assert(!packet_ready(1));
    stage_test_packet(); PACKET_SLOT->manual=1; assert(!packet_ready(1));
    stage_test_packet(); test_keyed(); BEACON_COMMAND=0xa6;
    count=PACKET_SLOT->symbols;
    aprs_ptt_poc_step();
    assert(APRS_STATE->active && (APRS_STATE->band&0x80) && APRS_STATE->symbol_count==count);
    {
        struct aprs_state expected;
        uint16_t samples[8];
        unsigned j;
        aprs_state_begin(&expected,(uint16_t)count,379,189,0);
        for(i=0;i<count*16u;++i) {
            uint32_t half=(i&1u)?APRS_BUFFER_B_ADDRESS:APRS_BUFFER_A_ADDRESS;
            aprs_refill(&expected,samples,(const uint8_t *)&MMIO8(APRS_SLOT_PACKED));
            aprs_tgi3a_entry();
            for(j=0;j<8;++j) assert(MMIO16(half+2*j)==samples[j]);
        }
        aprs_tgi3a_entry(); aprs_tgi3a_entry();
    }
    aprs_ptt_poc_step();
    assert(APRS_STATE->done && !APRS_STATE->active && !APRS_STATE->lifecycle_fault);
    assert(APRS_STATE->symbol_index==count && APRS_STATE->isr_count==count*16u);
    assert(TPU3_TGRA==189 && TPU8_TGRA==379);
    reset(); test_keyed(); BEACON_COMMAND=0xa6; aprs_ptt_poc_step();
    assert(starts==0 && APRS_STATE->lifecycle_phase==APRS_POC_FAULT);
    puts("dynamic packet: freshness, changed fix, corrupt NRZI/FCS, manual gate, full refill, no-slot refusal passed");
}
extern unsigned beacon_run_requests, beacon_run_routes, beacon_run_cleanups, beacon_run_releases;
#define RUN_STATE_HOST ((volatile struct beacon_status *)&MMIO8(0x1c310))
/* A measured fix: state 3, mode 2, valid age pair, a real container. */
static void measured_fix(void)
{
    static const uint8_t rec[12] = {12,0x87,0x00,'N',123,0xb2,0x66,'W',0,0,0x0f,0x32};
    unsigned i;
    MMIO8(0x13909) = 3; MMIO8(0x13b7e) = 2;
    MMIO8(0x13b7f) = 1; MMIO8(0x13b80) = 0; MMIO8(0x13b81) = 48;
    for (i = 0; i < 12; ++i) MMIO8(0x13b8a + i) = rec[i];
    {
        static const uint8_t text[] = "12345600N123456700W";
        MMIO8(0x13909) = 1; MMIO8(0x14d00) = 0x20;
        for (i = 0; i < 19; ++i) MMIO8(0x14d0f+i) = text[i];
    }
}
static void counters_clear(void)
{ beacon_run_requests = beacon_run_routes = beacon_run_cleanups = beacon_run_releases = 0; }
static void key_hold(uint8_t id)
{
    unsigned i;
    MMIO8(0x12046) = 0x1d; MMIO8(0x12047) = id;
    /* The slot fires on the same pass the hold completes, so step just past it:
     * stepping further would hit the key timeout, which the fault test wants. */
    for (i = 0; i < RUN_HOLD + 2u; ++i) aprs_run_step();
}
static void become_keyed(void)
{
    TX_PATH_STATE = 0xc0; MMIO8(0x65c) = 0xc0; MMIO8(0x11fdd) = 0;
}
static void become_routed(void)
{
    MMIO8(0xe686) = 0x4c; MMIO8(0xad09) = 0x10; MMIO8(0x8c030) = 8;
    MMIO8(0x10319) = 1; MMIO8(0x1034b) = 1; MMIO8(0x880c4) = 0xdf;
    TPU3_TGRA = 189; TPU8_TGRA = 379;
}
static void runner_tests(void)
{
    /* counters are process globals; each scenario starts from zero */
    volatile struct beacon_status *r;
    unsigned i, guard, n;

    /* Disarmed: nothing is ever requested, however long it runs. */
    reset(); counters_clear(); measured_fix();
    for (i = 0; i < 5000; ++i) aprs_run_step();
    assert(!beacon_run_requests && !beacon_run_routes);

    /* Hold MENU: armed, the first slot publishes a measured packet and keys. */
    reset(); counters_clear(); measured_fix(); key_hold(0x01);
    r = RUN_STATE_HOST;
    assert(r->armed && r->phase == BEACON_PHASE_REQUEST && beacon_run_requests);
    assert(PACKET_SLOT->magic == APRS_SLOT_MAGIC && PACKET_SLOT->manual == 0);
    assert(PACKET_SLOT->symbols > 0 && PACKET_SLOT->frame_len >= 18);
    assert(aprs_dynamic_ready());          /* the firmware arm check accepts it */

    /* keyed -> route -> staged begin -> completion -> release */
    guard = 0;
    while (r->phase != BEACON_PHASE_STREAM && guard++ < 1000) {
        become_keyed();
        if (r->phase == BEACON_PHASE_ROUTE) become_routed();
        aprs_run_step();
    }
    assert(r->phase == BEACON_PHASE_STREAM && APRS_STATE->active);
    /* Drive the real ISR over the whole frame (16 refills per symbol) + drain,
     * exactly as the hardware does; the ISR restores the timers when it ends. */
    {
        unsigned refills = PACKET_SLOT->symbols * 16u + 2u;
        for (i = 0; i < refills; ++i) { become_keyed(); aprs_tgi3a_entry(); }
    }
    assert(APRS_STATE->done && !APRS_STATE->active);
    assert(TPU3_TGRA == 189 && TPU8_TGRA == 379);
    /* Completion is seen while still keyed; the FSM then releases. */
    aprs_run_step();
    assert(r->phase == BEACON_PHASE_RELEASE);
    TX_PATH_STATE = 0;                       /* stock dropped TX: release done */
    for (i = 0; i < 5 && r->phase != BEACON_PHASE_IDLE; ++i) aprs_run_step();
    assert(r->phase == BEACON_PHASE_IDLE && r->frames == 1);
    assert(beacon_run_cleanups == 1 && beacon_run_releases >= 1);

    /* The next slot waits for the whole interval. */
    i = beacon_run_requests;
    MMIO8(0x12046) = 0; MMIO8(0x12047) = 0;
    while (r->passes < RUN_INTERVAL - 200u) aprs_run_step();
    assert(beacon_run_requests == i);

    /* General reset, arm with no fix: the slot is skipped, never sent. */
    reset(); counters_clear(); key_hold(0x01);
    r = RUN_STATE_HOST;
    assert(r->armed && r->phase == BEACON_PHASE_IDLE && r->skipped == 1 && !beacon_run_requests);
    assert(PACKET_SLOT->magic == 0);

    /* QUICK disarms and nothing further is scheduled. */
    i = r->next_slot;
    MMIO8(0x12046) = 0x1d; MMIO8(0x12047) = 0x04;
    for (n = 0; n < 1400; ++n) aprs_run_step();
    assert(!r->armed);
    while (r->passes < i + 10u) aprs_run_step();
    assert(r->next_slot == i);

    /* Frequency gate: armed on a non-APRS channel -> slot skipped, nothing keyed. */
    reset(); counters_clear(); measured_fix();
    beacon_run_host_hz = 146520000u; beacon_run_host_busy = 0;
    key_hold(0x01);
    r = RUN_STATE_HOST;
    assert(r->armed && r->phase == BEACON_PHASE_IDLE && !beacon_run_requests);
    assert(r->skipped_freq == 1 && (r->flags & BEACON_FLAG_LAST_FREQ));
    /* Busy channel: slot skipped, nothing keyed over the signal. */
    reset(); counters_clear(); measured_fix();
    beacon_run_host_hz = RUN_APRS_HZ; beacon_run_host_busy = 1;
    key_hold(0x01);
    r = RUN_STATE_HOST;
    assert(r->armed && r->phase == BEACON_PHASE_IDLE && !beacon_run_requests);
    assert(r->skipped_busy == 1 && (r->flags & BEACON_FLAG_LAST_BUSY));
    beacon_run_host_busy = 0;

    /* Route never ready: the fault latches, TX is released, no retry. */
    reset(); counters_clear(); measured_fix(); key_hold(0x01);
    r = RUN_STATE_HOST;
    for (n = 0; n < 800; ++n) { become_keyed(); aprs_run_step(); }
    assert(r->phase == BEACON_PHASE_FAULT && r->fault == BEACON_FAULT_ROUTE && !r->armed);
    i = beacon_run_requests;                 /* nothing may be requested again */
    TX_PATH_STATE = 0;
    for (n = 0; n < 20; ++n) aprs_run_step();
    assert(r->phase == BEACON_PHASE_FAULT && beacon_run_requests == i);
    puts("runner: disarmed, key-armed, measured-fix-only, interval, QUICK disarm, fault latch passed");
}

/* REVIEW-1.32 item 4: with the platform not armed the runner does nothing,
 * even with stale "armed" state in RAM (a warm reset before plat_arm). */
static void test_platform_gate(void)
{
    volatile struct beacon_status *r = (volatile struct beacon_status *)(beacon_test_ram + 0x1c310);
    unsigned i;
    reset();
    for (i = 0; i < 4; ++i) aprs_run_step();       /* initialise the status block */
    r->armed = 1; r->next_slot = 0;                /* stale: armed, slot due */
    MMIO32(0x1c000) = 0;                           /* plat_entry cleared it */
    beacon_run_requests = 0;
    {
        uint32_t passes = r->passes;
        for (i = 0; i < 5000; ++i) aprs_run_step();
        assert(r->passes == passes);                /* not even a pass counted */
    }
    assert(beacon_run_requests == 0);
    assert(r->phase == BEACON_PHASE_IDLE);
}

/* The frequency gate compares against the constant: zeroing the RAM copy
 * must not let a wrong channel through. */
static void test_freq_gate_fail_closed(void)
{
    volatile struct beacon_status *r = (volatile struct beacon_status *)(beacon_test_ram + 0x1c310);
    unsigned i;
    reset();
    beacon_run_host_hz = 146520000u;               /* 146.52, not APRS */
    for (i = 0; i < 4; ++i) aprs_run_step();
    r->freq_hz = 0;                                /* corrupted display copy */
    r->armed = 1; r->next_slot = r->passes + 1;
    beacon_run_requests = 0;
    for (i = 0; i < 10; ++i) aprs_run_step();
    assert(r->skipped_freq >= 1 && beacon_run_requests == 0);
    assert(r->phase == BEACON_PHASE_IDLE);
    beacon_run_host_hz = RUN_APRS_HZ;
}


int main(void)
{
    unsigned i;
    reset();
    /* Warm SRAM must not arm a burst; before platform arming ISR is stock. */
    memset((void *)APRS_STATE, 0xff, sizeof *APRS_STATE);
    BEACON_COMMAND = 0xa5;
    aprs_beacon_reset();
    assert(!BEACON_COMMAND && !APRS_STATE->active);
    api_record();
    MMIO32(0x1c000) = 0;
    aprs_tgi3a_entry();
    assert(stock_calls == 1);
    MMIO32(0x1c000) = 0x4e49374f;
    test_keyed();
    for (i = 0; i < 20; ++i) aprs_ptt_poc_step();
    assert(!starts);                       /* PTT alone is insufficient */
    arm();
    for (i = 0; i < APRS_FIXED_SYMBOL_COUNT * 16u; ++i) aprs_tgi3a_entry();
    assert(APRS_STATE->done && APRS_STATE->active && APRS_STATE->draining == 2);
    aprs_tgi3a_entry();
    assert(APRS_STATE->active && APRS_STATE->draining == 1);
    aprs_tgi3a_entry();
    assert(!APRS_STATE->active && TPU3_TGRA == 189 && TPU8_TGRA == 379);
    for (i = 0; i < 16; ++i) assert(MMIO16(APRS_BUFFER_A_ADDRESS + i*2) == 0x200);
    aprs_ptt_poc_step();
    assert(stops == 1 && APRS_STATE->lifecycle_phase == APRS_POC_DONE);
    for (i = 0; i < 10; ++i) aprs_ptt_poc_step();
    assert(starts == 1);                    /* one frame per arm */
    TX_PATH_STATE = 0;
    aprs_ptt_poc_step();
    test_keyed();
    aprs_ptt_poc_step();
    assert(starts == 1);                    /* next press still needs arm */

    reset(); arm();
    TX_PATH_STATE = 0;
    aprs_tgi3a_entry();
    assert(APRS_STATE->tx_lost && !APRS_STATE->active && TPU3_TGRA == 189);
    aprs_ptt_poc_step();
    assert(TPU8_TGRA == 379);

    reset(); arm();
    MMIO8(0x65c) = 0;
    aprs_ptt_poc_step();
    assert(APRS_STATE->lifecycle_phase == APRS_POC_FAULT);
    assert(!APRS_STATE->active && TPU8_TGRA == 379);

    reset(); arm();
    for (i = 0; i < APRS_STALL_PASSES; ++i) aprs_ptt_poc_step();
    assert(APRS_STATE->lifecycle_fault == APRS_POC_STALL && !APRS_STATE->active);
    assert(stops == 1);
    BEACON_COMMAND = 0xa5;
    aprs_ptt_poc_step();
    assert(starts == 1);                    /* fault latch */

    reset(); test_keyed(); DIGITAL_AUDIO_FLAGS = 0x40; BEACON_COMMAND = 0xa5;
    aprs_ptt_poc_step(); assert(starts == 0 && !APRS_STATE->active);
    reset(); arm(); BEACON_COMMAND = 0xff;
    aprs_ptt_poc_step();
    assert(!APRS_STATE->active && APRS_STATE->lifecycle_phase == APRS_POC_FAULT);
    assert(TPU3_TGRA == 189 && TPU8_TGRA == 379);
    dynamic_tests();
    runner_tests();
    test_platform_gate();
    test_freq_gate_fail_closed();
    puts("runner: platform gate (stale armed state inert) and fail-closed frequency gate passed");
    puts("beacon: reset, explicit arm, complete/drain, no retry, TX loss, stall, abort passed");
    return 0;
}
