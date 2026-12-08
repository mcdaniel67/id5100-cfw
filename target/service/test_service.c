#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "service.h"

struct fake {
    struct aprs_service_input in;
    unsigned hw_run, stop_fail, start_fail, frames, last_budget, permits, aborts;
    unsigned stop_count, start_count, tx_calls;
};
static void snapshot(void *ctx, struct aprs_service_input *out) { *out = ((struct fake *)ctx)->in; }
static int rx_set(void *ctx, unsigned enabled)
{
    struct fake *f = ctx;
    if (enabled) {
        ++f->start_count;
        f->hw_run = 1; /* partial initialization can fail after hardware starts */
        return !f->start_fail;
    }
    ++f->stop_count;
    if (f->stop_fail) return 0;
    f->hw_run = 0;
    return 1;
}
static void rx_step(void *ctx, unsigned budget)
{
    struct fake *f = ctx;
    assert(f->hw_run && !f->in.tx_active && !f->in.tx_due);
    ++f->frames; f->last_budget = budget;
}
static void tx_step(void *ctx, uint32_t now, unsigned clock, unsigned permit)
{
    struct fake *f = ctx;
    assert(now == f->in.now_ms);
    ++f->tx_calls;
    if (permit == SERVICE_TX_ALLOWED) { assert(!f->hw_run); ++f->permits; }
    if ((!clock || permit == SERVICE_TX_RESOURCE_FAULT) && f->in.tx_active) {
        ++f->aborts; f->in.tx_active = 0;
    }
    if (clock && permit == SERVICE_TX_ALLOWED && f->in.tx_due) { f->in.tx_due = 0; f->in.tx_active = 1; }
}
static const struct aprs_service_ops OPS = { snapshot, rx_set, rx_step, tx_step };
static void reset(struct fake *f, struct aprs_service *s)
{
    memset(f, 0, sizeof *f);
    f->in.clock_ok = f->in.rx_eligible = 1;
    f->hw_run = 1; /* warm private state must not bypass the first real stop */
    aprs_service_init(s, &OPS, f);
}
int main(void)
{
    struct fake f;
    struct aprs_service s;
    unsigned count;
    reset(&f, &s);
    aprs_service_step(&s);
    assert(f.stop_count == 1 && f.start_count == 1 && s.rx == SERVICE_RX_RUN);
    assert(f.last_budget == APRS_SERVICE_SAMPLE_BUDGET);
    count = f.stop_count;
    aprs_service_step(&s);
    assert(f.stop_count == count && f.start_count == 1); /* steady RX is not restarted */

    f.in.tx_due = 1;
    aprs_service_step(&s);
    assert(f.in.tx_active && !f.hw_run && s.reason == SERVICE_TX);
    count = f.frames;
    aprs_service_step(&s);
    assert(f.frames == count && !f.hw_run); /* includes TX RELEASE period */
    f.in.tx_active = 0;
    f.in.rx_eligible = 0; /* stock TX/tone ownership has not cleared yet */
    aprs_service_step(&s);
    assert(!f.hw_run && s.reason == SERVICE_MODE);
    f.in.rx_eligible = 1;
    aprs_service_step(&s);
    assert(f.hw_run && s.reason == SERVICE_OK);

    f.in.tx_due = 1; f.stop_fail = 1;
    count = f.permits;
    aprs_service_step(&s);
    assert(s.rx == SERVICE_RX_FAULT && f.permits == count && !f.in.tx_active);
    f.stop_fail = 0;
    aprs_service_step(&s);
    assert(!f.hw_run && s.rx == SERVICE_RX_FAULT && f.permits == count);

    reset(&f, &s); f.start_fail = 1;
    aprs_service_step(&s);
    assert(s.rx == SERVICE_RX_FAULT && !f.hw_run && f.stop_count == 2);

    reset(&f, &s); f.in.clock_ok = 0; f.in.tx_active = 1;
    aprs_service_step(&s);
    assert(!f.hw_run && f.aborts == 1 && !f.in.tx_active && s.reason == SERVICE_CLOCK);
    f.in.clock_ok = 1;
    aprs_service_step(&s);
    assert(f.hw_run); /* RX may recover; runner independently latches its TX fault */

    aprs_service_init(&s, 0, &f);
    aprs_service_step(&s);
    assert(s.reason == SERVICE_BAD_OPS);
    puts("service: pause before key, release ownership, bounded RX, failure cleanup and clock loss passed");
    return 0;
}
