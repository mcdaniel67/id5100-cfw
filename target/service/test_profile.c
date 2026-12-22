/* Real integrated arming namespace, using the existing target-core fixtures. */
#define INTEGRATED_BUILD
void aprs_run_step(void);
#define main legacy_fixture_tests
#include "test_beacon.c"
#undef main
uint8_t aprs_channel;
uint8_t aprs_owner;
void aprs_run_step(void) { aprs_run_step_at(0, 1, SERVICE_TX_ALLOWED); }
#include "service.c"
static uint32_t now;
static unsigned receiving, stop_fail;
static void snap(void *ctx, struct aprs_service_input *out)
{
    volatile struct beacon_status *r = RUN_STATE_HOST;
    (void)ctx;
    out->now_ms = now; out->clock_ok = 1; out->rx_eligible = !MMIO8(0x11d3b) && !(TX_PATH_STATE & 0x80);
    out->tx_due = (r->armed || (r->flags & BEACON_MANUAL)) && r->phase == BEACON_PHASE_IDLE && (r->flags & BEACON_READY);
    out->tx_active = r->phase >= BEACON_PHASE_REQUEST && r->phase <= BEACON_PHASE_RELEASE;
}
static int set_rx(void *ctx, unsigned enabled)
{ (void)ctx; if (!enabled && stop_fail) return 0; receiving = enabled; return 1; }
static void step_rx(void *ctx, unsigned budget) { (void)ctx; (void)budget; assert(receiving); }
static void step_tx(void *ctx, uint32_t ms, unsigned valid, unsigned permit)
{ (void)ctx; if (permit == SERVICE_TX_ALLOWED) assert(!receiving); aprs_run_step_at(ms, valid, permit); }
static void handoff_test(void)
{
    const struct aprs_service_ops ops = {snap, set_rx, step_rx, step_tx};
    struct aprs_service s;
    volatile struct beacon_status *r = RUN_STATE_HOST;
    unsigned i;
    reset(); counters_clear(); measured_fix(); beacon_run_host_busy = 1;
    receiving = stop_fail = now = 0;
    aprs_service_init(&s, &ops, 0);
    aprs_service_step(&s);
    MMIO8(0x1c3f8) = 'A';
    aprs_service_step(&s);
    now = 100000; aprs_service_step(&s);
    assert(receiving && !beacon_run_requests && r->reserved == WAIT_CHANNEL);
    beacon_run_host_busy = 0; aprs_service_step(&s);
    assert(receiving);
    now += 1001; aprs_service_step(&s);
    assert(!beacon_run_requests); /* READY is observed by coordinator before request */
    aprs_service_step(&s);
    assert(!receiving && beacon_run_requests == 1);
    become_keyed(); aprs_service_step(&s);
    become_routed(); aprs_service_step(&s);
    for (i = 0; i < PACKET_SLOT->symbols * 16u + 2u; ++i) aprs_tgi3a_entry();
    aprs_service_step(&s);
    TX_PATH_STATE = 0; aprs_service_step(&s);
    assert(receiving && r->frames == 1 && r->next_slot == now + RUN_INTERVAL);
    /* A failed RX stop must latch instead of requesting transmission. */
    reset(); counters_clear(); measured_fix(); beacon_run_host_busy = 0;
    receiving = stop_fail = now = 0;
    aprs_service_init(&s, &ops, 0); aprs_service_step(&s);
    MMIO8(0x1c3f8) = 'A'; aprs_service_step(&s);
    stop_fail = 1; counters_clear();
    now += 1001; aprs_service_step(&s);
    aprs_service_step(&s);
    assert(!beacon_run_requests && r->fault == BEACON_FAULT_RX && !r->armed);
}
static void voice_priority_test(void)
{
    const struct aprs_service_ops ops = {snap, set_rx, step_rx, step_tx};
    struct aprs_service service;
    volatile struct beacon_status *r = RUN_STATE_HOST;
    unsigned phase;
    for (phase=BEACON_PHASE_REQUEST; phase<=BEACON_PHASE_STREAM; ++phase) {
        unsigned requests;
        reset(); counters_clear(); measured_fix();
        receiving = stop_fail = now = 0;
        beacon_run_host_busy = 0;
        aprs_service_init(&service, &ops, 0);
        MMIO8(0x11d3b) = 1;
        aprs_service_step(&service);
        MMIO8(0x1c3f8) = 'A'; aprs_service_step(&service);
        now += 1001; aprs_service_step(&service);
        assert(r->reserved == WAIT_VOICE && !beacon_run_requests && !receiving);
        MMIO8(0x11d3b) = 0; aprs_service_step(&service);
        now += 1001; aprs_service_step(&service);
        aprs_service_step(&service);
        if (phase >= BEACON_PHASE_ROUTE) { become_keyed(); aprs_service_step(&service); }
        if (phase == BEACON_PHASE_STREAM) { become_routed(); aprs_service_step(&service); }
        assert(r->phase == phase && !receiving);
        requests = beacon_run_requests;
        MMIO8(0x11d3b) = 1; aprs_service_step(&service);
        now += RUN_BURST_TIMEOUT + 1u; aprs_service_step(&service);
        assert(r->phase == BEACON_PHASE_RELEASE && !r->fault && !r->frames);
        assert(!APRS_STATE->active && !receiving && !beacon_run_releases);
        assert(beacon_run_requests == requests);
        assert(beacon_run_cleanups == (phase == BEACON_PHASE_REQUEST ? 0u : 1u));
        /* Mic still owns stock TX after the switch opens, then bounces. */
        TX_PATH_STATE = 0x80;
        for (unsigned i=0; i<3; ++i) {
            MMIO8(0x11d3b) = i==1;
            now += 10;
            aprs_service_step(&service);
            assert(r->phase == BEACON_PHASE_RELEASE && !r->fault && !receiving);
            assert(beacon_run_requests == requests && beacon_run_releases == (i==2 ? 2u : 1u));
        }
        MMIO8(0x11d3b) = 0; TX_PATH_STATE = 0; aprs_service_step(&service);
        assert(r->phase == BEACON_PHASE_IDLE && receiving && r->armed && !r->fault);
        assert(r->next_slot == now + 1000u);
    }
}

static void manual_test(void)
{
    volatile struct beacon_status *r=RUN_STATE_HOST;
    struct aprs_settings *settings;unsigned i;uint32_t last;
    reset();counters_clear();measured_fix();beacon_run_host_hz=RUN_APRS_HZ;beacon_run_host_busy=1;
    aprs_run_step_at(0,1,SERVICE_TX_BLOCKED);settings=aprs_settings_state();
    settings->draft.interval_s=330;settings->draft.packet.source.ssid=12;
    assert(aprs_settings_apply(1));
    MMIO8(0x1c3f8)='N';aprs_run_step_at(10,1,SERVICE_TX_BLOCKED);
    assert(!r->armed && (r->flags&BEACON_MANUAL) && (r->flags&BEACON_PENDING));
    assert(r->reserved==WAIT_CHANNEL && !beacon_run_requests);
    MMIO8(0x1c3f8)='D';aprs_run_step_at(11,1,SERVICE_TX_ALLOWED);
    assert(!(r->flags&BEACON_MANUAL) && !(r->flags&BEACON_PENDING) && !beacon_run_requests);
    MMIO8(0x1c3f8)='N';aprs_run_step_at(20,1,SERVICE_TX_BLOCKED);
    beacon_run_host_busy=0;aprs_run_step_at(30,1,SERVICE_TX_BLOCKED);
    aprs_run_step_at(1031,1,SERVICE_TX_ALLOWED);
    assert(!r->armed && r->phase==BEACON_PHASE_REQUEST && beacon_run_requests);
    assert((((unsigned)MMIO8(APRS_SLOT_FRAME+13u)>>1)&15u)==12u);
    assert(r->interval==330000u);
    become_keyed();aprs_run_step_at(1032,1,SERVICE_TX_ALLOWED);
    MMIO8(0x14d0f + 5u) = '1'; /* GPS changes during key-up. */
    become_routed();aprs_run_step_at(1033,1,SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_STREAM && !r->fault);
    for(i=0;i<PACKET_SLOT->symbols*16u+2u;++i)aprs_tgi3a_entry();
    aprs_run_step_at(1034,1,SERVICE_TX_ALLOWED);TX_PATH_STATE=0;aprs_run_step_at(1035,1,SERVICE_TX_ALLOWED);
    assert(!r->armed && r->frames==1 && r->phase==BEACON_PHASE_IDLE && r->next_slot==331035u);
    last=((volatile struct beacon_status_timed *)r)->last_tx_ms;
    MMIO8(0x1c3f8)='N';aprs_run_step_at(last+1,1,SERVICE_TX_ALLOWED);
    assert(!(r->flags&BEACON_MANUAL)); /* rate limit does not enable AUTO */
    /* A lost fix after key-up releases TX and preserves the one-shot. */
    reset(); counters_clear(); measured_fix();
    MMIO8(0x1c3f8) = 'N'; aprs_run_step_at(10, 1, SERVICE_TX_BLOCKED);
    aprs_run_step_at(1011, 1, SERVICE_TX_ALLOWED);
    become_keyed(); aprs_run_step_at(1012, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_ROUTE);
    become_routed(); MMIO8(0x14d00) = 0;
    aprs_run_step_at(1013, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_RELEASE && !r->fault && !r->armed);
    assert((r->flags & BEACON_MANUAL) && beacon_run_releases == 1 && !r->frames);
    TX_PATH_STATE = 0; aprs_run_step_at(1014, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_IDLE && r->next_slot == 2014);
    /* Ownership, rather than a saved band preference, selects the APRS side. */
    reset();counters_clear();measured_fix();aprs_run_step_at(0,1,SERVICE_TX_BLOCKED);
    settings=aprs_settings_state();settings->draft.band=1;assert(aprs_settings_apply(1));
    MMIO8(0x1c3f8)='N';aprs_run_step_at(30000,1,SERVICE_TX_ALLOWED);
    assert(!r->armed && !beacon_run_requests && r->reserved==WAIT_CLEAR);
    aprs_run_step_at(31001,1,SERVICE_TX_ALLOWED);
    assert(r->phase==BEACON_PHASE_REQUEST && beacon_run_requests==1);
}

static void band_owner_test(void)
{
    volatile struct beacon_status *r = RUN_STATE_HOST;
    reset(); counters_clear(); measured_fix();
    aprs_owner = APRS_NONE;
    MMIO8(0x1c3f8) = 'A'; aprs_run_step_at(1, 1, SERVICE_TX_ALLOWED);
    MMIO8(0x1c3f8) = 'N'; aprs_run_step_at(2, 1, SERVICE_TX_ALLOWED);
    assert(!r->armed && !(r->flags & (BEACON_PENDING | BEACON_MANUAL)) && !beacon_run_requests);

    aprs_owner = 1;
    MMIO8(0x1c3f8) = 'N'; aprs_run_step_at(4, 1, SERVICE_TX_ALLOWED);
    assert(r->reserved == WAIT_BAND && !beacon_run_requests);
    beacon_run_host_band = 1;
    MMIO8(0x122a1u + 0x39u + 12u) = 0x08;
    aprs_run_step_at(5, 1, SERVICE_TX_ALLOWED);
    assert(r->reserved == WAIT_FREQUENCY && !beacon_run_requests);
    MMIO8(0x122a1u + 0x39u + 12u) = 0;
    aprs_run_step_at(6, 1, SERVICE_TX_ALLOWED);
    aprs_run_step_at(1007, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_REQUEST && beacon_run_requests == 1);
    become_keyed();
    MMIO8(0x11fdf) = 2;  /* stock confirms B and the expected keyed frequency */
    aprs_run_step_at(1008, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_ROUTE && beacon_run_routes == 1);
    become_routed();
    beacon_run_host_tx_hz += 600000;  /* reject changed TX frequency before modulation */
    aprs_run_step_at(1009, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_RELEASE && beacon_run_releases == 1);
    assert(!APRS_STATE->active && !r->armed && !(r->flags & BEACON_MANUAL));

    beacon_run_host_tx_hz = RUN_APRS_HZ;
    reset(); counters_clear(); measured_fix();
    MMIO8(0x1c3f8) = 'A'; aprs_run_step_at(1, 1, SERVICE_TX_BLOCKED);
    aprs_run_step_at(1002, 1, SERVICE_TX_ALLOWED);
    become_keyed();
    MMIO8(0x11fdf) = 2;
    aprs_run_step_at(1003, 1, SERVICE_TX_ALLOWED);
    become_routed();
    aprs_run_step_at(1004, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_STREAM && APRS_STATE->active);
    assert((APRS_STATE->band & 0x7fu) == 1u);
    aprs_owner = APRS_NONE;
    aprs_run_step_at(1005, 1, SERVICE_TX_ALLOWED);
    assert(!r->armed && r->phase == BEACON_PHASE_RELEASE && !APRS_STATE->active);

    aprs_owner = 1;
    reset(); counters_clear(); measured_fix();
    MMIO8(0x1c3f8) = 'N'; aprs_run_step_at(1, 1, SERVICE_TX_BLOCKED);
    assert(r->flags & BEACON_MANUAL);
    aprs_owner = APRS_NONE; aprs_run_step_at(2, 1, SERVICE_TX_ALLOWED);
    assert(!(r->flags & (BEACON_MANUAL | BEACON_PENDING)) && !beacon_run_requests);

    aprs_owner = 1;
    MMIO8(0x1c3f8) = 'A'; aprs_run_step_at(1, 1, SERVICE_TX_BLOCKED);
    assert(r->armed && r->flags & BEACON_PENDING);
    aprs_owner = APRS_NONE; aprs_run_step_at(2000, 1, SERVICE_TX_ALLOWED);
    assert(!r->armed && !(r->flags & (BEACON_READY | BEACON_PENDING)) && !beacon_run_requests);
    aprs_owner = 0;
    beacon_run_host_band = 0;
}
/* Fault paths of the shipped (integrated, timed) runner. Each case drives the
 * runner into a phase, injects one failure and checks that TX is released,
 * the route is left when it was entered, modulation stopped and the fault
 * latched with arming cleared. */
static uint32_t to_phase(unsigned target)
{
    volatile struct beacon_status *r = RUN_STATE_HOST;
    const uint32_t t = 2001;
    reset(); counters_clear(); measured_fix();
    beacon_run_host_hz = RUN_APRS_HZ; beacon_run_host_busy = 0;
    MMIO8(0x1c3f8) = 'A'; aprs_run_step_at(1000, 1, SERVICE_TX_BLOCKED);
    aprs_run_step_at(t, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_REQUEST && beacon_run_requests);
    if (target >= BEACON_PHASE_ROUTE) {
        become_keyed(); aprs_run_step_at(t + 1, 1, SERVICE_TX_ALLOWED);
        assert(r->phase == BEACON_PHASE_ROUTE && beacon_run_routes == 1);
    }
    if (target >= BEACON_PHASE_STREAM) {
        become_routed(); aprs_run_step_at(t + 2, 1, SERVICE_TX_ALLOWED);
        assert(r->phase == BEACON_PHASE_STREAM && APRS_STATE->active);
    }
    return t + (target >= BEACON_PHASE_STREAM ? 2u : target >= BEACON_PHASE_ROUTE ? 1u : 0u);
}
static void assert_latched(uint8_t fault, unsigned route_left)
{
    volatile struct beacon_status *r = RUN_STATE_HOST;
    assert(r->phase == BEACON_PHASE_FAULT && r->fault == fault && !r->armed);
    assert(!(r->flags & (BEACON_PENDING | BEACON_CLEAR | BEACON_READY | BEACON_MANUAL)));
    assert(!APRS_STATE->active && beacon_run_releases >= 1);
    assert(beacon_run_cleanups == route_left);
}
/* A latched fault refuses AUTO and Beacon Now and never requests TX again. */
static void assert_stays_latched(uint32_t from)
{
    volatile struct beacon_status *r = RUN_STATE_HOST;
    uint8_t fault = r->fault;
    uint32_t i;
    counters_clear();
    MMIO8(0x1c3f8) = 'A'; aprs_run_step_at(from, 1, SERVICE_TX_ALLOWED);
    assert(!r->armed && !MMIO8(0x1c3f8));
    MMIO8(0x1c3f8) = 'N'; aprs_run_step_at(from + 1, 1, SERVICE_TX_ALLOWED);
    assert(!(r->flags & BEACON_MANUAL));
    for (i = 2; i < 400000u; i += 997u) aprs_run_step_at(from + i, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_FAULT && r->fault == fault && !beacon_run_requests);
}
/* A pre-RF fault with AUTO armed retries after the cooldown, at most three
 * times an hour; ARM and DISARM clear it at once because TX is idle. */
static void key_fault_recovery(uint32_t at)
{
    volatile struct beacon_status *r = RUN_STATE_HOST;
    uint32_t n, t = at, requests;
    counters_clear();
    MMIO8(0x1c3f8) = 'N'; aprs_run_step_at(t + 1, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_FAULT && !(r->flags & BEACON_MANUAL));
    aprs_run_step_at(t + 59999u, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_FAULT && !beacon_run_requests);
    MMIO8(0x11d3b) = 1; /* mic PTT held: never retry under voice */
    aprs_run_step_at(t + 60000u, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_FAULT);
    MMIO8(0x11d3b) = 0;
    for (n = 1; n <= 3; ++n) {
        aprs_run_step_at(t + 60000u, 1, SERVICE_TX_ALLOWED);
        assert(r->phase != BEACON_PHASE_FAULT && r->armed && r->fault == BEACON_FAULT_NONE);
        /* Stock still never keys: the retry walks the gates and times out again. */
        for (t += 60000u; r->phase != BEACON_PHASE_FAULT; t += 10u)
            aprs_run_step_at(t, 1, SERVICE_TX_ALLOWED);
        assert(r->fault == BEACON_FAULT_KEY && beacon_run_requests);
    }
    requests = beacon_run_requests;
    aprs_run_step_at(t + 600000u, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_FAULT && beacon_run_requests == requests); /* hourly cap */
    /* DISARM acknowledges and stops retries. */
    MMIO8(0x1c3f8) = 'D'; aprs_run_step_at(t + 600001u, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_IDLE && !r->fault && !r->armed);
    aprs_run_step_at(t + 7200000u, 1, SERVICE_TX_ALLOWED);
    assert(!r->armed && beacon_run_requests == requests);
    /* A fresh fault, then ARM clears and re-arms immediately. */
    t = to_phase(BEACON_PHASE_REQUEST);
    aprs_run_step_at(t + RUN_KEY_TIMEOUT + 1u, 1, SERVICE_TX_ALLOWED);
    assert_latched(BEACON_FAULT_KEY, 0);
    MMIO8(0x1c3f8) = 'A'; aprs_run_step_at(t + RUN_KEY_TIMEOUT + 2u, 1, SERVICE_TX_ALLOWED);
    assert(r->phase != BEACON_PHASE_FAULT && r->armed && !MMIO8(0x1c3f8));
}
/* A route timeout had the transmitter keyed: it never retries by itself, even
 * after stock unkeys. An ARM pressed during a clock fault is dropped. */
static void route_and_clock_commands(void)
{
    volatile struct beacon_status *r = RUN_STATE_HOST;
    uint32_t t = to_phase(BEACON_PHASE_ROUTE);
    aprs_run_step_at(t + RUN_ROUTE_TIMEOUT + 1u, 1, SERVICE_TX_ALLOWED);
    assert_latched(BEACON_FAULT_ROUTE, 1);
    TX_PATH_STATE = 0; counters_clear();
    aprs_run_step_at(t + 3600000u, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_FAULT && r->fault == BEACON_FAULT_ROUTE && !beacon_run_requests);
    MMIO8(0x1c3f8) = 'D'; aprs_run_step_at(t + 3600001u, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_IDLE && !r->armed);
    /* Clock fault: the pressed ARM is consumed while the clock is bad. */
    aprs_run_step_at(t + 3600002u, 0, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_FAULT && r->fault == BEACON_FAULT_CLOCK);
    MMIO8(0x1c3f8) = 'A'; aprs_run_step_at(t + 3600003u, 0, SERVICE_TX_ALLOWED);
    assert(!MMIO8(0x1c3f8));
    aprs_run_step_at(t + 3600004u, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_FAULT && !r->armed);   /* nothing armed later */
}
/* A fault taken while keyed stays latched: ARM is refused until stock unkeys. */
static void keyed_fault_needs_idle(void)
{
    volatile struct beacon_status *r = RUN_STATE_HOST;
    uint32_t t = to_phase(BEACON_PHASE_STREAM);
    TX_PATH_STATE = 0; aprs_run_step_at(t + 1, 1, SERVICE_TX_ALLOWED);
    assert_latched(BEACON_FAULT_TX_LOST, 1);
    TX_PATH_STATE = 0x80;   /* stock still reports keyed */
    MMIO8(0x1c3f8) = 'A'; aprs_run_step_at(t + 2, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_FAULT && !r->armed);
    aprs_run_step_at(t + 200000u, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_FAULT); /* RF-on faults never auto-retry */
    TX_PATH_STATE = 0; counters_clear();
    aprs_run_step_at(t + 400000u, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_FAULT && !beacon_run_requests);
    MMIO8(0x1c3f8) = 'A'; aprs_run_step_at(t + 400001u, 1, SERVICE_TX_ALLOWED);
    assert(r->phase != BEACON_PHASE_FAULT && r->armed);
}
static void fault_path_tests(void)
{
    volatile struct beacon_status *r = RUN_STATE_HOST;
    uint32_t t, i;

    /* Stock never reports keyed: release the request, no route to leave. */
    t = to_phase(BEACON_PHASE_REQUEST);
    aprs_run_step_at(t + RUN_KEY_TIMEOUT, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_REQUEST);
    aprs_run_step_at(t + RUN_KEY_TIMEOUT + 1u, 1, SERVICE_TX_ALLOWED);
    assert_latched(BEACON_FAULT_KEY, 0);
    key_fault_recovery(t + RUN_KEY_TIMEOUT + 1u);

    /* Keyed but the audio route never becomes ready. */
    t = to_phase(BEACON_PHASE_ROUTE);
    aprs_run_step_at(t + RUN_ROUTE_TIMEOUT + 1u, 1, SERVICE_TX_ALLOWED);
    assert_latched(BEACON_FAULT_ROUTE, 1);
    assert_stays_latched(t + 1000u);

    /* Key drops out underneath us while entering the route. */
    t = to_phase(BEACON_PHASE_ROUTE);
    TX_PATH_STATE = 0; aprs_run_step_at(t + 1, 1, SERVICE_TX_ALLOWED);
    assert_latched(BEACON_FAULT_TX_LOST, 1);

    /* Key drops out mid-stream. */
    t = to_phase(BEACON_PHASE_STREAM);
    TX_PATH_STATE = 0; aprs_run_step_at(t + 1, 1, SERVICE_TX_ALLOWED);
    assert_latched(BEACON_FAULT_TX_LOST, 1);

    /* The sample ISR never runs: 150 ms grace before the first refill. */
    t = to_phase(BEACON_PHASE_STREAM);
    aprs_run_step_at(t + 149u, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_STREAM);
    aprs_run_step_at(t + 150u, 1, SERVICE_TX_ALLOWED);
    assert_latched(BEACON_FAULT_STALL, 1);
    assert_stays_latched(t + 1000u);

    /* The ISR starts, then stops: 20 ms once progress has been seen. */
    t = to_phase(BEACON_PHASE_STREAM);
    aprs_tgi3a_entry(); aprs_run_step_at(t + 1, 1, SERVICE_TX_ALLOWED);
    aprs_run_step_at(t + 20u, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_STREAM);
    aprs_run_step_at(t + 21u, 1, SERVICE_TX_ALLOWED);
    assert_latched(BEACON_FAULT_STALL, 1);

    /* An ISR that keeps advancing but never finishes cannot hold PTT past
     * the absolute burst deadline. */
    t = to_phase(BEACON_PHASE_STREAM);
    for (i = 10; r->phase == BEACON_PHASE_STREAM; i += 10u) {
        assert(i <= RUN_BURST_TIMEOUT);
        aprs_tgi3a_entry();
        aprs_run_step_at(t + i, 1, SERVICE_TX_ALLOWED);
    }
    assert(i - 10u == RUN_BURST_TIMEOUT);
    assert_latched(BEACON_FAULT_DEADLINE, 1);

    /* Clock qualification lost mid-stream. */
    t = to_phase(BEACON_PHASE_STREAM);
    aprs_run_step_at(t + 1, 0, SERVICE_TX_ALLOWED);
    assert_latched(BEACON_FAULT_CLOCK, 1);

    /* Coordinator reports a receiver resource fault mid-stream. */
    t = to_phase(BEACON_PHASE_STREAM);
    aprs_run_step_at(t + 1, 1, SERVICE_TX_RESOURCE_FAULT);
    assert_latched(BEACON_FAULT_RX, 1);

    /* Frame done but stock never unkeys: RELEASE has its own deadline. */
    t = to_phase(BEACON_PHASE_STREAM);
    for (i = 0; i < PACKET_SLOT->symbols * 16u + 2u; ++i) aprs_tgi3a_entry();
    aprs_run_step_at(t + 1, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_RELEASE && r->frames == 1);
    aprs_run_step_at(t + 1 + RUN_BURST_TIMEOUT, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_RELEASE);
    aprs_run_step_at(t + 2 + RUN_BURST_TIMEOUT, 1, SERVICE_TX_ALLOWED);
    assert_latched(BEACON_FAULT_DEADLINE, 1);

    /* A settings save in progress blocks a due beacon without consuming it. */
    reset(); counters_clear(); measured_fix(); beacon_run_host_busy = 0;
    MMIO8(0x1c3f8) = 'A'; aprs_run_step_at(1000, 1, SERVICE_TX_BLOCKED);
    aprs_settings_state()->save_requested = 1;
    aprs_run_step_at(5000, 1, SERVICE_TX_ALLOWED);
    assert(r->armed && (r->flags & BEACON_PENDING) && r->reserved == WAIT_VOICE);
    assert(!beacon_run_requests);
    aprs_settings_state()->save_requested = 0;
    aprs_run_step_at(5001, 1, SERVICE_TX_ALLOWED);
    aprs_run_step_at(6002, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_REQUEST && beacon_run_requests == 1);

    /* The next slot after a completed burst wraps past 2^32 ms correctly. */
    reset(); counters_clear(); measured_fix(); beacon_run_host_busy = 0;
    t = 0xfffe0000u; /* ~131 s before 2^32; the 180 s interval must wrap */
    MMIO8(0x1c3f8) = 'A'; aprs_run_step_at(t, 1, SERVICE_TX_BLOCKED);
    aprs_run_step_at(t + 1001u, 1, SERVICE_TX_ALLOWED);
    become_keyed(); aprs_run_step_at(t + 1002u, 1, SERVICE_TX_ALLOWED);
    become_routed(); aprs_run_step_at(t + 1003u, 1, SERVICE_TX_ALLOWED);
    for (i = 0; i < PACKET_SLOT->symbols * 16u + 2u; ++i) aprs_tgi3a_entry();
    aprs_run_step_at(t + 1004u, 1, SERVICE_TX_ALLOWED);
    TX_PATH_STATE = 0; aprs_run_step_at(t + 1005u, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_IDLE && r->frames == 1);
    t += 1005u;
    assert(r->next_slot == t + 180000u && r->next_slot < t); /* wrapped */
    counters_clear();
    aprs_run_step_at(t + 179999u, 1, SERVICE_TX_ALLOWED);
    assert(!(r->flags & BEACON_PENDING) && !beacon_run_requests);
    aprs_run_step_at(t + 180000u, 1, SERVICE_TX_ALLOWED);
    assert(r->flags & BEACON_PENDING);
}
static void motion(uint32_t at, unsigned knots, unsigned course)
{
    volatile struct aprs_motion *m = MOTION;
    m->at = at; m->speed_knots = (uint16_t)knots; m->course = (uint16_t)course; m->valid = 1;
}
/* From an idle armed runner whose slot is due at t: one whole beacon. */
static uint32_t transmit(uint32_t t)
{
    volatile struct beacon_status *r = RUN_STATE_HOST;
    unsigned i, frames = r->frames;
    aprs_run_step_at(t, 1, SERVICE_TX_BLOCKED);
    aprs_run_step_at(t += 1001, 1, SERVICE_TX_ALLOWED);
    assert(r->phase == BEACON_PHASE_REQUEST);
    become_keyed(); aprs_run_step_at(++t, 1, SERVICE_TX_ALLOWED);
    become_routed(); aprs_run_step_at(++t, 1, SERVICE_TX_ALLOWED);
    for (i = 0; i < PACKET_SLOT->symbols * 16u + 2u; ++i) aprs_tgi3a_entry();
    aprs_run_step_at(++t, 1, SERVICE_TX_ALLOWED);
    TX_PATH_STATE = 0; aprs_run_step_at(++t, 1, SERVICE_TX_ALLOWED);
    TONE_ID = 0x30; MMIO8(0xe686) = 0; MMIO8(0xad09) = 0;
    assert(r->phase == BEACON_PHASE_IDLE && r->frames == frames + 1u && !r->fault);
    return t;
}
static int due(uint32_t t)
{
    aprs_run_step_at(t, 1, SERVICE_TX_BLOCKED);
    return (RUN_STATE_HOST->flags & BEACON_PENDING) != 0;
}
static void smart_start(unsigned smart)
{
    reset(); counters_clear(); measured_fix(); beacon_run_host_busy = 0;
    if (smart) aprs_settings_state()->active.band |= APRS_PREF_SMART;
    MOTION->tx_course = APRS_NO_COURSE;
    aprs_run_step_at(0, 1, SERVICE_TX_BLOCKED);
}
static void smart_test(void)
{
    volatile struct beacon_status *r = RUN_STATE_HOST;
    uint32_t t, k;
    static const char extension[] = "090/060";
    /* Off (the default): motion changes neither the timing nor the frame. */
    smart_start(0); motion(1, 60, 90); MMIO8(0x1c3f8) = 'A';
    t = transmit(1); assert(r->interval == 180000u && r->next_slot == t + 180000u);
    for (k = 0; k + 7u < SLOT->frame_len; ++k)
        assert(memcmp((void *)&MMIO8(APRS_SLOT_FRAME + k), extension, 7));
    motion(t + 40000u, 60, 200); assert(!due(t + 40000u) && r->next_slot == t + 180000u);
    /* Motion alone never arms or transmits. */
    smart_start(1); motion(1, 60, 90); counters_clear();
    for (k = 1; k < 4000000u; k += 9000u) { motion(k, 60, k % 360u); aprs_run_step_at(k, 1, SERVICE_TX_ALLOWED); }
    assert(!r->armed && !beacon_run_requests && !(r->flags & BEACON_PENDING));
    /* On at 60 knots: 90 s, and the frame carries course and speed. */
    smart_start(1); motion(1, 60, 90); MMIO8(0x1c3f8) = 'A';
    t = transmit(1);
    assert(r->interval == 90000u && r->next_slot == t + 90000u && MOTION->tx_course == 90);
    for (k = 0; k + 7u < SLOT->frame_len && memcmp((void *)&MMIO8(APRS_SLOT_FRAME + k), extension, 7); ++k) {}
    assert(k + 7u < SLOT->frame_len);
    /* Half the speed, twice the interval; never slower than the saved one while moving. */
    motion(t + 1000u, 26, 90); assert(!due(t + 1000u) && r->next_slot == t + 180000u);
    motion(t + 2000u, 5, 90); assert(!due(t + 2000u) && r->next_slot == t + 180000u);
    /* Stopped: 30 minutes. A stale estimate falls back to the fixed rate. */
    motion(t + 3000u, 1, 90); assert(!due(t + 3000u) && r->next_slot == t + SMART_STOPPED_MS);
    assert(!due(t + 23000u) && r->next_slot == t + 180000u);
    /* A gentle bend waits for the timer; a turn does not, after 30 s. */
    motion(t + 24000u, 60, 180); assert(!due(t + 24000u));
    motion(t + 31000u, 60, 110); assert(!due(t + 31000u));
    motion(t + 32000u, 60, 125); assert(due(t + 32000u));
    /* The turn went through every normal gate: a busy channel still holds it. */
    beacon_run_host_busy = 1; counters_clear();
    aprs_run_step_at(t + 40000u, 1, SERVICE_TX_ALLOWED);
    assert(r->reserved == WAIT_CHANNEL && !beacon_run_requests);
    beacon_run_host_busy = 0; motion(t + 41000u, 60, 125);
    t = transmit(t + 41000u); assert(MOTION->tx_course == 125);
    assert(!due(t + 31000u)); /* same course: no second corner beacon */
    /* North wraps: 350 to 010 is a 20 degree bend. */
    MOTION->tx_course = 350; motion(t + 32000u, 60, 10); assert(!due(t + 32000u));
    motion(t + 33000u, 60, 30); assert(due(t + 33000u));
    /* Disarm cancels it, and motion cannot bring it back. */
    MMIO8(0x1c3f8) = 'D'; assert(!due(t + 34000u));
    motion(t + 200000u, 60, 200); assert(!due(t + 200000u) && !r->armed);
}

int main(void)
{
    volatile struct beacon_status *r = RUN_STATE_HOST;
    unsigned i;
    smart_test();
    reset(); counters_clear(); measured_fix();
    MMIO8(0x12046) = 1; MMIO8(0x12047) = 1;
    for (i = 0; i < 5000; ++i) aprs_run_step_at(i, 1, SERVICE_TX_ALLOWED);
    assert(!r->armed && !beacon_run_requests); /* MENU/touch cannot arm profile */
    MMIO8(0x1c3f8) = 'A';
    aprs_run_step_at(5001, 1, SERVICE_TX_BLOCKED);
    assert(r->armed && !MMIO8(0x1c3f8) && !beacon_run_requests);
    aprs_run_step_at(6002, 1, SERVICE_TX_ALLOWED);
    assert(beacon_run_requests && r->phase == BEACON_PHASE_REQUEST);
    MMIO8(0x1c3f8) = 'D';
    aprs_run_step_at(6003, 1, SERVICE_TX_BLOCKED);
    assert(!r->armed && !MMIO8(0x1c3f8));
    aprs_run_step_at(7000, 0, SERVICE_TX_BLOCKED);
    assert(r->fault == BEACON_FAULT_CLOCK && beacon_run_releases);
    /* One pending opportunity survives carrier, GPS and ownership changes. */
    reset(); counters_clear(); measured_fix();
    beacon_run_host_hz = RUN_APRS_HZ; beacon_run_host_busy = 1;
    MMIO8(0x1c3f8) = 'A';
    aprs_run_step_at(0xfffffff0u, 1, SERVICE_TX_BLOCKED);
    assert(r->flags & BEACON_PENDING);
    assert(r->reserved == WAIT_CHANNEL && !r->skipped);
    for (i = 0; i < 5000; ++i) aprs_run_step_at(i, 1, SERVICE_TX_BLOCKED);
    assert(!beacon_run_requests && !r->skipped);
    beacon_run_host_busy = 0;
    aprs_run_step_at(5000, 1, SERVICE_TX_BLOCKED);
    {
        volatile struct beacon_status_timed *t = (volatile struct beacon_status_timed *)r;
        uint32_t deadline = t->clear_deadline_ms;
        assert(deadline >= 5500 && deadline <= 6000);
        aprs_run_step_at(deadline-1, 1, SERVICE_TX_BLOCKED);
        assert(!(r->flags & BEACON_READY));
        beacon_run_host_busy = 1;
        aprs_run_step_at(deadline, 1, SERVICE_TX_ALLOWED);
        assert(!beacon_run_requests && !(r->flags & BEACON_CLEAR));
        beacon_run_host_busy = 0; MMIO8(0x14d00) = 0;
        aprs_run_step_at(7000, 1, SERVICE_TX_ALLOWED);
        assert(r->reserved == WAIT_GPS && !beacon_run_requests);
        measured_fix(); beacon_run_host_hz = 146520000;
        aprs_run_step_at(7001, 1, SERVICE_TX_ALLOWED);
        assert(r->reserved == WAIT_FREQUENCY && !beacon_run_requests);
        beacon_run_host_hz = RUN_APRS_HZ;
        for (aprs_channel=1; aprs_channel<3u; ++aprs_channel) {
            aprs_run_step_at(7002,1,SERVICE_TX_ALLOWED);
            assert(!r->armed && !beacon_run_requests && !(r->flags & (BEACON_PENDING | BEACON_CLEAR)));
        }
        aprs_channel=APRS_NA;
        MMIO8(0x1400c) = 1;
        MMIO8(0x1c3f8) = 'A';
        aprs_run_step_at(7002, 1, SERVICE_TX_ALLOWED);
        assert(r->reserved == WAIT_VOICE);
        MMIO8(0x1400c) = 0;
        aprs_run_step_at(8000, 1, SERVICE_TX_BLOCKED);
        aprs_run_step_at(9001, 1, SERVICE_TX_BLOCKED);
        assert(r->flags & BEACON_READY);
        assert(!beacon_run_requests);
        /* Change position AFTER qualifying clear: the actual frame must use it. */
        MMIO8(0x14d0f) = '4'; MMIO8(0x14d10) = '7';
        aprs_run_step_at(9002, 1, SERVICE_TX_ALLOWED);
        assert(beacon_run_requests == 1 && r->phase == BEACON_PHASE_REQUEST);
        assert(!(r->flags & BEACON_PENDING));
        assert(memchr((const void *)&MMIO8(APRS_SLOT_FRAME), '!', PACKET_SLOT->frame_len));
        assert(((const uint8_t *)&MMIO8(APRS_SLOT_FRAME))[24] == '4');
        assert(((const uint8_t *)&MMIO8(APRS_SLOT_FRAME))[25] == '7');
        become_keyed(); aprs_run_step_at(9003, 1, SERVICE_TX_ALLOWED);
        become_routed(); aprs_run_step_at(9004, 1, SERVICE_TX_ALLOWED);
        for (i = 0; i < PACKET_SLOT->symbols * 16u + 2u; ++i) aprs_tgi3a_entry();
        aprs_run_step_at(9005, 1, SERVICE_TX_ALLOWED);
        TX_PATH_STATE = 0;
        aprs_run_step_at(9006, 1, SERVICE_TX_ALLOWED);
        assert(r->phase == BEACON_PHASE_IDLE && r->frames == 1);
        assert(r->next_slot == 189006 && t->last_tx_ms == 9006);
        aprs_run_step_at(9007, 1, SERVICE_TX_ALLOWED);
        assert(!(r->flags & BEACON_PENDING));
    }
    reset(); counters_clear(); measured_fix(); beacon_run_host_busy = 0;
    MMIO8(0x1c3f8) = 'A';
    aprs_run_step_at(0xffffff00u, 1, SERVICE_TX_BLOCKED);
    {
        volatile struct beacon_status_timed *t = (volatile struct beacon_status_timed *)r;
        aprs_run_step_at(t->clear_deadline_ms, 1, SERVICE_TX_BLOCKED);
        assert(r->flags & BEACON_READY); /* clear deadline wraps safely */
    }
    MMIO8(0x1c3f8) = 'D';
    aprs_run_step_at(2000, 1, SERVICE_TX_ALLOWED);
    assert(!r->armed && !(r->flags & BEACON_PENDING) && !beacon_run_requests);
    manual_test();
    band_owner_test();
    voice_priority_test();
    handoff_test();
    fault_path_tests();
    keyed_fault_needs_idle();
    route_and_clock_commands();
    puts("fault paths: key/route timeout, TX lost, stall, deadline, clock/RX loss, release timeout, latch, save block, slot wrap passed");
    puts("pending: carrier/rebusy, backoff, GPS/voice/frequency, fresh position, completion cadence, disarm and wrap passed");
    puts("integrated profile: screen events inert, explicit arm permission, disarm and clock-fault release passed");
    return 0;
}
