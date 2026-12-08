#include <stdint.h>
static uint32_t test_now;
static unsigned test_clock_ok = 1, test_permit = 1;
void aprs_run_step(void);
/* Reuse the RF-proven core's existing host fixtures and full-packet ISR test. */
#define main legacy_fixture_tests
#include "../beacon/test_beacon.c"
#undef main
#include "service.c"

void aprs_run_step(void)
{
    aprs_run_step_at(test_now++, test_clock_ok, test_permit);
}
static void fresh(void)
{
    test_now = 0; test_clock_ok = test_permit = 1;
    beacon_run_host_hz = RUN_APRS_HZ; beacon_run_host_busy = 0;
    reset(); counters_clear(); measured_fix();
}
static void stream(void)
{
    fresh(); key_hold(0x01);
    become_keyed(); aprs_run_step();
    become_routed(); aprs_run_step();
    assert(RUN_STATE_HOST->phase == BEACON_PHASE_STREAM);
}
static void arm_at(uint32_t now)
{
    aprs_run_step_at(now, 1, 1);
    RUN_STATE_HOST->armed = 1;
    RUN_STATE_HOST->next_slot = now;
}

struct integration { unsigned rx_running, samples, stop_fail; };
static void service_snapshot(void *ctx, struct aprs_service_input *out)
{
    volatile struct beacon_status *r = RUN_STATE_HOST;
    (void)ctx;
    out->now_ms = test_now;
    out->clock_ok = test_clock_ok;
    out->rx_eligible = !(TX_PATH_STATE & 0x80u);
    out->tx_active = r->magic == BEACON_STATUS_MAGIC &&
        r->phase >= BEACON_PHASE_REQUEST && r->phase <= BEACON_PHASE_RELEASE;
    out->tx_due = r->magic == BEACON_STATUS_MAGIC && r->armed &&
        r->phase == BEACON_PHASE_IDLE && (int32_t)(test_now - r->next_slot) >= 0;
}
static int service_rx_set(void *ctx, unsigned enabled)
{
    struct integration *f = ctx;
    if (!enabled && f->stop_fail) return 0;
    f->rx_running = enabled;
    return 1;
}
static void service_rx_step(void *ctx, unsigned budget)
{
    struct integration *f = ctx;
    assert(f->rx_running && budget == APRS_SERVICE_SAMPLE_BUDGET);
    f->samples += budget;
}
static void service_tx_step(void *ctx, uint32_t now, unsigned valid, unsigned permit)
{
    struct integration *f = ctx;
    if (permit == SERVICE_TX_ALLOWED) assert(!f->rx_running);
    aprs_run_step_at(now, valid, permit);
}
static void integration_test(void)
{
    static const struct aprs_service_ops ops = {
        service_snapshot, service_rx_set, service_rx_step, service_tx_step
    };
    struct integration f = {0};
    struct aprs_service s;
    unsigned i, samples;
    fresh();
    aprs_service_init(&s, &ops, &f);
    aprs_service_step(&s);
    assert(f.rx_running && !beacon_run_requests);
    RUN_STATE_HOST->armed = 1;
    RUN_STATE_HOST->next_slot = test_now;
    aprs_service_step(&s);
    assert(!f.rx_running && beacon_run_requests && RUN_STATE_HOST->phase == BEACON_PHASE_REQUEST);
    become_keyed(); aprs_service_step(&s);
    become_routed(); aprs_service_step(&s);
    assert(APRS_STATE->active && RUN_STATE_HOST->phase == BEACON_PHASE_STREAM);
    samples = f.samples;
    for (i = 0; i < PACKET_SLOT->symbols * 16u + 2u; ++i) aprs_tgi3a_entry();
    aprs_service_step(&s);
    assert(RUN_STATE_HOST->phase == BEACON_PHASE_RELEASE && !f.rx_running && f.samples == samples);
    TX_PATH_STATE = 0;
    aprs_service_step(&s);
    assert(RUN_STATE_HOST->phase == BEACON_PHASE_IDLE && f.rx_running && RUN_STATE_HOST->frames == 1);

    fresh(); f.rx_running = 1; f.stop_fail = 1;
    aprs_service_init(&s, &ops, &f);
    aprs_service_step(&s);
    assert(!beacon_run_requests && RUN_STATE_HOST->fault == BEACON_FAULT_RX);
    assert(s.reason == SERVICE_RX_FAILED);

    stream(); f.rx_running = 1; f.stop_fail = 1;
    aprs_service_init(&s, &ops, &f);
    aprs_service_step(&s);
    assert(RUN_STATE_HOST->fault == BEACON_FAULT_RX && !APRS_STATE->active);
    assert(beacon_run_cleanups && beacon_run_releases);
}
int main(void)
{
    volatile struct beacon_status *r = RUN_STATE_HOST;
    unsigned i;
    uint32_t start;
    fresh();
    /* The old core/packet/ISR checks also run with the timed runner. */
    legacy_fixture_tests();

    fresh(); arm_at(0);
    for (i = 0; i < 10000; ++i) aprs_run_step_at(0, 1, 0);
    assert(!beacon_run_requests && r->next_slot == 0); /* no pause acknowledgement */
    aprs_run_step_at(0, 1, 1);
    assert(r->phase == BEACON_PHASE_REQUEST && beacon_run_requests);
    assert(r->rev == BEACON_STATUS_TIMED_REV && r->interval == 180000u);

    /* Busy slots have the same wall-clock cadence at any loop rate. */
    fresh(); beacon_run_host_busy = 1; arm_at(10);
    aprs_run_step_at(10, 1, 1);
    assert(r->skipped == 1 && r->next_slot == 180010u);
    for (i = 0; i < 20000; ++i) aprs_run_step_at(11, 1, 1);
    assert(r->skipped == 1);
    aprs_run_step_at(180009u, 1, 1); assert(r->skipped == 1);
    aprs_run_step_at(180010u, 1, 1); assert(r->skipped == 2);

    /* Key hold depends on elapsed time, including across uint32 wrap. */
    fresh(); beacon_run_host_busy = 1;
    MMIO8(0x12046) = 1; MMIO8(0x12047) = 1;
    start = UINT32_MAX - 500u;
    aprs_run_step_at(start, 1, 1);
    for (i = 0; i < 5000; ++i) aprs_run_step_at(start, 1, 1);
    assert(!r->armed);
    aprs_run_step_at(start + 999u, 1, 1); assert(!r->armed);
    aprs_run_step_at(start + 1000u, 1, 1); assert(r->armed && r->skipped == 1);
    aprs_run_step_at(start + 180999u, 1, 1); assert(r->skipped == 1);
    aprs_run_step_at(start + 181000u, 1, 1); assert(r->skipped == 2);

    /* Even an ISR that keeps advancing cannot evade the stream deadline. */
    stream(); start = r->started;
    for (i = 0; i < RUN_BURST_TIMEOUT; ++i) {
        APRS_STATE->isr_count++;
        aprs_run_step_at(start + i, 1, 1);
    }
    assert(r->phase == BEACON_PHASE_STREAM);
    aprs_run_step_at(start + RUN_BURST_TIMEOUT, 1, 1);
    assert(r->phase == BEACON_PHASE_FAULT && r->fault == BEACON_FAULT_DEADLINE);
    assert(!r->armed && !APRS_STATE->active && beacon_run_cleanups && beacon_run_releases);

    /* Repeated passes in the same millisecond are not an ISR stall. */
    stream(); start = r->started;
    for (i = 0; i < 10000; ++i) aprs_run_step_at(start, 1, 1);
    assert(r->phase == BEACON_PHASE_STREAM);
    aprs_run_step_at(start + 150u, 1, 1);
    assert(r->fault == BEACON_FAULT_STALL);

    stream(); aprs_run_step_at(0, 0, 0);
    assert(r->fault == BEACON_FAULT_CLOCK && !r->armed && !APRS_STATE->active);
    fresh(); arm_at(20); aprs_run_step_at(20, 0, 1);
    assert(!beacon_run_requests && r->fault == BEACON_FAULT_CLOCK);
    integration_test();
    puts("timed runner: RX permission, cadence/hold under load, wrap, absolute deadline and clock loss passed");
    puts("integrated service/runner: real packet ISR, pause-before-request, resume-after-release and pause failure passed");
    return 0;
}
