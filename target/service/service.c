#include "service.h"
#include "layout.h"

void aprs_service_init(struct aprs_service *s, const struct aprs_service_ops *ops, void *ctx)
{
    s->ops = ops;
    s->ctx = ctx;
    s->steps = 0;
    s->rx = SERVICE_RX_UNKNOWN; /* first step must acknowledge a real stop */
    s->reason = SERVICE_OK;
}

void aprs_service_step(struct aprs_service *s)
{
    struct aprs_service_input in = {0};
    const struct aprs_service_ops *o = s->ops;
    unsigned permit = 0;
    if (!o || !o->snapshot || !o->rx_set || !o->rx_step || !o->tx_step) {
        s->reason = SERVICE_BAD_OPS;
        return;
    }
    ++s->steps;
    o->snapshot(s->ctx, &in);
    if (s->rx == SERVICE_RX_UNKNOWN || !in.clock_ok || !in.rx_eligible ||
        in.tx_due || in.tx_active || s->rx == SERVICE_RX_FAULT) {
        if (s->rx != SERVICE_RX_OFF) {
            if (o->rx_set(s->ctx, 0)) {
                /* A hardware failure latches. Continue trying to stop but
                 * require explicit reinitialization before any restart/TX. */
                if (s->rx != SERVICE_RX_FAULT) s->rx = SERVICE_RX_OFF;
            } else s->rx = SERVICE_RX_FAULT;
        }
    }
    permit = s->rx == SERVICE_RX_FAULT ? SERVICE_TX_RESOURCE_FAULT :
        (in.clock_ok && s->rx == SERVICE_RX_OFF ? SERVICE_TX_ALLOWED : SERVICE_TX_BLOCKED);
    o->tx_step(s->ctx, in.now_ms, in.clock_ok, permit);

    /* A rejected slot may already be in IDLE again; release RX promptly.
     * A completed stream is not enough: RELEASE must finish first, and stock
     * ownership must also clear in this fresh snapshot. */
    o->snapshot(s->ctx, &in);
    if (s->rx == SERVICE_RX_FAULT) { s->reason = SERVICE_RX_FAILED; return; }
    if ((!in.clock_ok || in.tx_due || in.tx_active || !in.rx_eligible) &&
        s->rx == SERVICE_RX_RUN) {
        if (!o->rx_set(s->ctx, 0)) {
            s->rx = SERVICE_RX_FAULT;
            s->reason = SERVICE_RX_FAILED;
            return;
        }
        s->rx = SERVICE_RX_OFF;
    }
    if (!in.clock_ok) { s->reason = SERVICE_CLOCK; return; }
    if (in.tx_due || in.tx_active) { s->reason = SERVICE_TX; return; }
    if (!in.rx_eligible) { s->reason = SERVICE_MODE; return; }
    if (s->rx == SERVICE_RX_OFF) {
        if (!o->rx_set(s->ctx, 1)) {
            s->rx = SERVICE_RX_FAULT;
            s->reason = SERVICE_RX_FAILED;
            /* A failed start can have partially enabled hardware. Stop it
             * immediately and retain the fault even if cleanup succeeds. */
            (void)o->rx_set(s->ctx, 0);
            return;
        }
        s->rx = SERVICE_RX_RUN;
    }
    s->reason = SERVICE_OK;
    o->rx_step(s->ctx, APRS_SERVICE_SAMPLE_BUDGET);
}
