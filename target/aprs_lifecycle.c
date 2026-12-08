#include "aprs_lifecycle.h"
#include "aprs_fixed.h"

static uint32_t now_of(const struct aprs_lifecycle *lc)
{
    return lc->ops->now_ms ? lc->ops->now_ms(lc->ctx) : 0u;
}

static int expired(uint32_t now, uint32_t deadline)
{
    return (int32_t)(now - deadline) >= 0;
}

static void latch(struct aprs_lifecycle *lc, enum aprs_fault fault)
{
    lc->fault = fault;
    lc->fault_latched = 1;
    lc->trigger = 0;
    lc->phase = APRS_FAULT;
}

static void call_abort(struct aprs_lifecycle *lc)
{
    if (lc->ops->abort)
        lc->ops->abort(lc->ctx);
}

static void call_unkey(struct aprs_lifecycle *lc)
{
    if (lc->ops->unkey)
        lc->ops->unkey(lc->ctx);
}

static void call_stop_tone(struct aprs_lifecycle *lc)
{
    if (lc->ops->stop_tone)
        lc->ops->stop_tone(lc->ctx);
}

static void fail_active(struct aprs_lifecycle *lc, enum aprs_fault fault)
{
    call_stop_tone(lc);
    call_abort(lc);
    call_unkey(lc);
    latch(lc, fault);
}

void aprs_lifecycle_init(struct aprs_lifecycle *lc,
                         const struct aprs_lifecycle_ops *ops, void *ctx)
{
    lc->ops = ops;
    lc->ctx = ctx;
    lc->phase = APRS_IDLE;
    lc->fault = APRS_FAULT_NONE;
    lc->band = 0;
    lc->trigger = 0;
    lc->fault_latched = 0;
    lc->stall_passes = 0;
    lc->unkey_sent = 0;
    lc->attempts = 0;
    lc->deadline_ms = 0;
    lc->cooldown_until_ms = 0;
    lc->last_isr_count = 0;
}

void aprs_lifecycle_kick(struct aprs_lifecycle *lc)
{
    if (!lc->fault_latched &&
        (lc->phase == APRS_IDLE || lc->phase == APRS_COOLDOWN))
        lc->trigger = 1;
}

void aprs_lifecycle_tick(struct aprs_lifecycle *lc)
{
    uint32_t now;

    if (!lc->ops || lc->phase == APRS_FAULT)
        return;
    now = now_of(lc);

    switch (lc->phase) {
    case APRS_IDLE:
        if (lc->trigger && expired(now, lc->cooldown_until_ms))
            lc->phase = APRS_GATE;
        break;

    case APRS_GATE: {
        int band;
        lc->trigger = 0;
        if (lc->ops->tx_request_pending && lc->ops->tx_request_pending(lc->ctx)) {
            lc->phase = APRS_IDLE;       /* someone else owns the request */
            break;
        }
        band = lc->ops->band ? lc->ops->band(lc->ctx) : -1;
        if (band < 0 || (unsigned)band >= APRS_MAX_BAND ||
            !(lc->ops->gate && lc->ops->gate(lc->ctx))) {
            lc->phase = APRS_IDLE;       /* skip this slot, no fault */
            break;
        }
        lc->band = (uint8_t)band;
        lc->unkey_sent = 0;
        lc->deadline_ms = now + APRS_REQUEST_TIMEOUT_MS;
        lc->phase = APRS_REQUEST_TX;
        break;
    }

    case APRS_REQUEST_TX:
        if (!(lc->ops->request_tx && lc->ops->request_tx(lc->ctx))) {
            call_unkey(lc);
            latch(lc, APRS_FAULT_REQUEST);
            break;
        }
        lc->deadline_ms = now + APRS_KEY_TIMEOUT_MS;
        lc->phase = APRS_WAIT_KEYED;
        break;

    case APRS_WAIT_KEYED:
        if (lc->ops->tx_keyed && lc->ops->tx_keyed(lc->ctx)) {
            lc->phase = APRS_ARM;
        } else if (expired(now, lc->deadline_ms)) {
            call_unkey(lc);
            latch(lc, APRS_FAULT_KEY_TIMEOUT);
        }
        break;

    case APRS_ARM:
        /* The stock sound layer establishes the DTMUTE gate state; the module
         * never writes PG3 itself.  If it refuses, do not key. */
        if (!(lc->ops->start_tone &&
              lc->ops->start_tone(lc->ctx, APRS_TONE_WINDOW_MS))) {
            call_unkey(lc);
            latch(lc, APRS_FAULT_AUDIO);
            break;
        }
        if (!(lc->ops->arm && lc->ops->arm(lc->ctx, lc->band)) ||
            !(lc->ops->is_armed && lc->ops->is_armed(lc->ctx))) {
            call_stop_tone(lc);
            call_abort(lc);
            call_unkey(lc);
            latch(lc, APRS_FAULT_ARM);
            break;
        }
        lc->last_isr_count = lc->ops->isr_count ? lc->ops->isr_count(lc->ctx) : 0;
        lc->stall_passes = 0;
        lc->phase = APRS_STREAM;
        break;

    case APRS_STREAM: {
        uint32_t count;
        if (lc->ops->tx_lost && lc->ops->tx_lost(lc->ctx)) {
            fail_active(lc, APRS_FAULT_TX_LOST);
            break;
        }
        if (lc->ops->is_done && lc->ops->is_done(lc->ctx)) {
            lc->deadline_ms = now + APRS_DRAIN_TIMEOUT_MS;
            lc->phase = APRS_DRAIN;
            break;
        }
        count = lc->ops->isr_count ? lc->ops->isr_count(lc->ctx) : 0;
        if (count == lc->last_isr_count) {
            if (++lc->stall_passes >= APRS_STALL_PASSES) {
                fail_active(lc, APRS_FAULT_STALL);
            }
        } else {
            lc->stall_passes = 0;
            lc->last_isr_count = count;
        }
        break;
    }

    case APRS_DRAIN:
        if (lc->ops->tx_lost && lc->ops->tx_lost(lc->ctx)) {
            fail_active(lc, APRS_FAULT_TX_LOST);
            break;
        }
        if (lc->ops->is_done && lc->ops->is_armed &&
            lc->ops->is_done(lc->ctx) && !lc->ops->is_armed(lc->ctx)) {
            if (!lc->unkey_sent) {
                call_stop_tone(lc);
                call_unkey(lc);
                lc->unkey_sent = 1;
            }
            lc->deadline_ms = now + APRS_UNKEY_TIMEOUT_MS;
            lc->phase = APRS_UNKEY;
        } else if (expired(now, lc->deadline_ms)) {
            fail_active(lc, APRS_FAULT_DRAIN_TIMEOUT);
        }
        break;

    case APRS_UNKEY:
        if (!lc->unkey_sent) {
            call_stop_tone(lc);
            call_unkey(lc);
            lc->unkey_sent = 1;
        }
        if (expired(now, lc->deadline_ms)) {
            latch(lc, APRS_FAULT_UNKEY_TIMEOUT); /* unkey already sent once */
            break;
        }
        if (!(lc->ops->tx_request_pending &&
              lc->ops->tx_request_pending(lc->ctx))) {
            if (lc->attempts != UINT16_MAX)
                ++lc->attempts;
            lc->cooldown_until_ms = now + APRS_COOLDOWN_MS;
            lc->trigger = 0;
            lc->phase = APRS_COOLDOWN;
        }
        break;

    case APRS_COOLDOWN:
        if (expired(now, lc->cooldown_until_ms))
            lc->phase = APRS_IDLE;
        break;

    case APRS_FAULT:
    default:
        break;
    }
}

const char *aprs_phase_name(enum aprs_phase phase)
{
    static const char *const names[] = {
        "IDLE", "GATE", "REQUEST_TX", "WAIT_KEYED", "ARM",
        "STREAM", "DRAIN", "UNKEY", "COOLDOWN", "FAULT",
    };
    if ((unsigned)phase >= sizeof(names) / sizeof(names[0]))
        return "?";
    return names[phase];
}

const char *aprs_fault_name(enum aprs_fault fault)
{
    static const char *const names[] = {
        "NONE", "REQUEST", "KEY_TIMEOUT", "AUDIO", "ARM", "TX_LOST",
        "STALL", "DRAIN_TIMEOUT", "UNKEY_TIMEOUT",
    };
    if ((unsigned)fault >= sizeof(names) / sizeof(names[0]))
        return "?";
    return names[fault];
}
