/* Cooperative RX/TX coordinator. Hardware bindings are supplied by the
 * integrated image, never inferred from the currently loaded RAM module. */
#ifndef ID5100_APRS_SERVICE_H
#define ID5100_APRS_SERVICE_H
#include <stdint.h>

#define APRS_SERVICE_SAMPLE_BUDGET 64u
enum aprs_service_rx { SERVICE_RX_UNKNOWN, SERVICE_RX_OFF, SERVICE_RX_RUN, SERVICE_RX_FAULT };
enum aprs_service_reason { SERVICE_OK, SERVICE_CLOCK, SERVICE_TX, SERVICE_MODE, SERVICE_RX_FAILED, SERVICE_BAD_OPS };
enum aprs_tx_permission { SERVICE_TX_BLOCKED = 0, SERVICE_TX_ALLOWED = 1, SERVICE_TX_RESOURCE_FAULT = 2 };

struct aprs_service_input {
    uint32_t now_ms;
    uint8_t clock_ok;
    uint8_t rx_eligible; /* qualified band A/channel/FM, no stock TX/tone owner */
    uint8_t tx_due;      /* armed IDLE runner whose slot is due */
    uint8_t tx_active;   /* request, route, stream or release (includes cleanup) */
};

struct aprs_service_ops {
    void (*snapshot)(void *ctx, struct aprs_service_input *out);
    /* Must return 1 only after hardware is in the requested state. Disabling
     * means CMT triggering AND both DMA channels stopped, not CTL_HOLD. */
    int (*rx_set)(void *ctx, unsigned enabled);
    void (*rx_step)(void *ctx, unsigned sample_budget);
    /* Only SERVICE_TX_ALLOWED authorizes transition from IDLE to TX request.
     * BLOCKED lets an existing burst finish; RESOURCE_FAULT aborts it. */
    void (*tx_step)(void *ctx, uint32_t now_ms, unsigned clock_ok, unsigned permit);
};

struct aprs_service {
    const struct aprs_service_ops *ops;
    void *ctx;
    uint32_t steps;
    uint8_t rx, reason;
};

void aprs_service_init(struct aprs_service *, const struct aprs_service_ops *, void *ctx);
void aprs_service_step(struct aprs_service *);
#endif
