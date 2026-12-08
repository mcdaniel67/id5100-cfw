#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "aprs_lifecycle.h"

struct fake {
    uint32_t now;
    int gate;
    int band;
    int request_ok;
    int pending;
    int keyed;
    int tx_lost;
    int arm_ok;
    int armed;
    int done;
    uint32_t isr;
    int unkey_clears_pending;
    int abort_calls;
    int unkey_calls;
    int request_calls;
    int start_ok;
    int start_calls;
    int stop_calls;
};

static int f_gate(void *p) { return ((struct fake *)p)->gate; }
static int f_band(void *p) { return ((struct fake *)p)->band; }
static int f_request(void *p) { struct fake *f = p; ++f->request_calls; return f->request_ok; }
static int f_pending(void *p) { return ((struct fake *)p)->pending; }
static int f_keyed(void *p) { return ((struct fake *)p)->keyed; }
static int f_tx_lost(void *p) { return ((struct fake *)p)->tx_lost; }
static int f_start_tone(void *p, uint32_t duration_ms) {
    struct fake *f = p;
    (void)duration_ms;
    ++f->start_calls;
    return f->start_ok;
}
static void f_stop_tone(void *p) { ++((struct fake *)p)->stop_calls; }
static int f_arm(void *p, uint8_t band) {
    struct fake *f = p;
    (void)band;
    f->armed = f->arm_ok;
    return f->arm_ok;
}
static int f_is_armed(void *p) { return ((struct fake *)p)->armed; }
static int f_is_done(void *p) { return ((struct fake *)p)->done; }
static uint32_t f_isr(void *p) { return ((struct fake *)p)->isr; }
static void f_abort(void *p) { struct fake *f = p; ++f->abort_calls; f->armed = 0; }
static void f_unkey(void *p) {
    struct fake *f = p;
    ++f->unkey_calls;
    if (f->unkey_clears_pending)
        f->pending = 0;
}
static uint32_t f_now(void *p) { return ((struct fake *)p)->now; }

static const struct aprs_lifecycle_ops OPS = {
    .gate = f_gate, .band = f_band, .request_tx = f_request,
    .tx_request_pending = f_pending, .tx_keyed = f_keyed,
    .tx_lost = f_tx_lost, .start_tone = f_start_tone,
    .stop_tone = f_stop_tone, .arm = f_arm, .is_armed = f_is_armed,
    .is_done = f_is_done, .isr_count = f_isr, .abort = f_abort,
    .unkey = f_unkey, .now_ms = f_now,
};

static void reset(struct fake *f, struct aprs_lifecycle *lc)
{
    memset(f, 0, sizeof(*f));
    f->band = 0;
    f->gate = 1;
    f->request_ok = 1;
    f->arm_ok = 1;
    f->start_ok = 1;
    f->unkey_clears_pending = 1;
    aprs_lifecycle_init(lc, &OPS, f);
}

static void tick(struct aprs_lifecycle *lc, struct fake *f, uint32_t now)
{
    f->now = now;
    aprs_lifecycle_tick(lc);
}

static void to_stream(struct aprs_lifecycle *lc, struct fake *f)
{
    aprs_lifecycle_kick(lc);
    tick(lc, f, 0);                 /* IDLE -> GATE */
    tick(lc, f, 0);                 /* GATE -> REQUEST_TX */
    tick(lc, f, 0);                 /* request -> WAIT_KEYED */
    f->keyed = 1;
    f->pending = 1;
    tick(lc, f, 0);                 /* WAIT_KEYED -> ARM */
    tick(lc, f, 0);                 /* ARM -> STREAM */
    assert(lc->phase == APRS_STREAM);
}

static void test_gate_skip(void)
{
    struct fake f;
    struct aprs_lifecycle lc;
    reset(&f, &lc);
    f.gate = 0;
    aprs_lifecycle_kick(&lc);
    tick(&lc, &f, 0);
    assert(lc.phase == APRS_GATE);
    tick(&lc, &f, 0);
    assert(lc.phase == APRS_IDLE);
    assert(lc.fault == APRS_FAULT_NONE);
    assert(f.request_calls == 0);
}

static void test_happy_path(void)
{
    struct fake f;
    struct aprs_lifecycle lc;
    reset(&f, &lc);
    to_stream(&lc, &f);
    assert(f.isr == 0);
    f.isr = 1;
    tick(&lc, &f, 1);               /* stream liveness */
    assert(lc.phase == APRS_STREAM);
    f.done = 1;
    tick(&lc, &f, 2);               /* STREAM -> DRAIN */
    assert(lc.phase == APRS_DRAIN);
    f.armed = 0;                    /* drain-center ISR disarmed */
    tick(&lc, &f, 2);               /* DRAIN -> UNKEY */
    assert(lc.phase == APRS_UNKEY);
    assert(f.unkey_calls == 1);
    tick(&lc, &f, 2);               /* pending cleared -> COOLDOWN */
    assert(lc.phase == APRS_COOLDOWN);
    tick(&lc, &f, 2 + APRS_COOLDOWN_MS);
    assert(lc.phase == APRS_IDLE);
    assert(lc.fault == APRS_FAULT_NONE);
    assert(lc.attempts == 1);
    assert(f.start_calls == 1);
    assert(f.stop_calls == 1);
}

static void test_request_refused(void)
{
    struct fake f;
    struct aprs_lifecycle lc;
    reset(&f, &lc);
    f.request_ok = 0;
    aprs_lifecycle_kick(&lc);
    tick(&lc, &f, 0);
    tick(&lc, &f, 0);
    tick(&lc, &f, 0);
    assert(lc.phase == APRS_FAULT);
    assert(lc.fault == APRS_FAULT_REQUEST);
    assert(f.unkey_calls == 1);
}

static void test_key_timeout(void)
{
    struct fake f;
    struct aprs_lifecycle lc;
    reset(&f, &lc);
    aprs_lifecycle_kick(&lc);
    tick(&lc, &f, 0);
    tick(&lc, &f, 0);
    tick(&lc, &f, 0);
    assert(lc.phase == APRS_WAIT_KEYED);
    tick(&lc, &f, APRS_KEY_TIMEOUT_MS + 1);
    assert(lc.phase == APRS_FAULT);
    assert(lc.fault == APRS_FAULT_KEY_TIMEOUT);
    assert(f.unkey_calls == 1);
}

static void test_start_tone_refused(void)
{
    struct fake f;
    struct aprs_lifecycle lc;
    reset(&f, &lc);
    f.start_ok = 0;
    aprs_lifecycle_kick(&lc);
    tick(&lc, &f, 0); tick(&lc, &f, 0); tick(&lc, &f, 0);
    f.keyed = 1;
    tick(&lc, &f, 0);
    tick(&lc, &f, 0);
    assert(lc.phase == APRS_FAULT);
    assert(lc.fault == APRS_FAULT_AUDIO);
    assert(f.start_calls == 1);
    assert(f.stop_calls == 0);
    assert(f.unkey_calls == 1);
}

static void test_arm_fail(void)
{
    struct fake f;
    struct aprs_lifecycle lc;
    reset(&f, &lc);
    f.arm_ok = 0;
    aprs_lifecycle_kick(&lc);
    tick(&lc, &f, 0); tick(&lc, &f, 0); tick(&lc, &f, 0);
    f.keyed = 1;
    tick(&lc, &f, 0);
    tick(&lc, &f, 0);
    assert(lc.phase == APRS_FAULT);
    assert(lc.fault == APRS_FAULT_ARM);
    assert(f.abort_calls == 1);
    assert(f.unkey_calls == 1);
    assert(f.stop_calls == 1);
}

static void test_tx_lost(void)
{
    struct fake f;
    struct aprs_lifecycle lc;
    reset(&f, &lc);
    to_stream(&lc, &f);
    f.tx_lost = 1;
    tick(&lc, &f, 1);
    assert(lc.phase == APRS_FAULT);
    assert(lc.fault == APRS_FAULT_TX_LOST);
    assert(f.abort_calls == 1);
    assert(f.unkey_calls == 1);
    assert(f.stop_calls == 1);
}

static void test_stall(void)
{
    struct fake f;
    struct aprs_lifecycle lc;
    unsigned i;
    reset(&f, &lc);
    to_stream(&lc, &f);
    for (i = 0; i < APRS_STALL_PASSES; ++i)
        tick(&lc, &f, i + 1);
    assert(lc.phase == APRS_FAULT);
    assert(lc.fault == APRS_FAULT_STALL);
    assert(f.abort_calls == 1);
    assert(f.unkey_calls == 1);
    assert(f.stop_calls == 1);
}

static void test_drain_timeout(void)
{
    struct fake f;
    struct aprs_lifecycle lc;
    reset(&f, &lc);
    to_stream(&lc, &f);
    f.done = 1;
    f.armed = 1;
    tick(&lc, &f, 1);
    assert(lc.phase == APRS_DRAIN);
    tick(&lc, &f, 1 + APRS_DRAIN_TIMEOUT_MS + 1);
    assert(lc.phase == APRS_FAULT);
    assert(lc.fault == APRS_FAULT_DRAIN_TIMEOUT);
    assert(f.stop_calls == 1);
}

static void test_unkey_timeout_no_retry(void)
{
    struct fake f;
    struct aprs_lifecycle lc;
    reset(&f, &lc);
    to_stream(&lc, &f);
    f.done = 1;
    f.armed = 0;
    f.unkey_clears_pending = 0;
    tick(&lc, &f, 1);
    tick(&lc, &f, 1);
    assert(lc.phase == APRS_UNKEY);
    assert(f.unkey_calls == 1);
    tick(&lc, &f, 1 + APRS_UNKEY_TIMEOUT_MS + 1);
    assert(lc.phase == APRS_FAULT);
    assert(lc.fault == APRS_FAULT_UNKEY_TIMEOUT);
    assert(f.unkey_calls == 1);     /* never retry */
    assert(f.stop_calls == 1);
}

static void test_gate_defers_for_other_request(void)
{
    struct fake f;
    struct aprs_lifecycle lc;
    reset(&f, &lc);
    f.pending = 1;
    aprs_lifecycle_kick(&lc);
    tick(&lc, &f, 0);
    tick(&lc, &f, 0);
    assert(lc.phase == APRS_IDLE);
    assert(lc.fault == APRS_FAULT_NONE);
    assert(f.request_calls == 0);
}

static void test_fault_latches(void)
{
    struct fake f;
    struct aprs_lifecycle lc;
    reset(&f, &lc);
    f.request_ok = 0;
    aprs_lifecycle_kick(&lc);
    tick(&lc, &f, 0); tick(&lc, &f, 0); tick(&lc, &f, 0);
    assert(lc.phase == APRS_FAULT);
    f.now = APRS_COOLDOWN_MS * 2;
    f.gate = 1;
    f.request_ok = 1;
    aprs_lifecycle_kick(&lc);
    tick(&lc, &f, f.now);
    assert(lc.phase == APRS_FAULT);
    assert(lc.fault == APRS_FAULT_REQUEST);
}

int main(void)
{
    test_gate_skip();
    test_happy_path();
    test_request_refused();
    test_key_timeout();
    test_start_tone_refused();
    test_arm_fail();
    test_tx_lost();
    test_stall();
    test_drain_timeout();
    test_unkey_timeout_no_retry();
    test_gate_defers_for_other_request();
    test_fault_latches();
    puts("aprs_lifecycle host tests: ok");
    return 0;
}
