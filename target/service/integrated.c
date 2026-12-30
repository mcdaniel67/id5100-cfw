/* Permanent receiver + timed TX, entered only after stock QUICK recovery. */
#include "../radio_set.h"
#include "layout.h"
#ifdef COMPANION
#include "link_start.h"
#endif
#include "../aprs_channel.h"

static uint8_t running_channel, running_band;
#include "../platform/plat.h"
#include "../aprs_fixed.h"
#include "../ui/aprs_target.h"
#include "../settings/runtime.h"

void aprsrx_init(void);
int aprsrx_rx_set(unsigned);
int aprsrx_rx_available(unsigned);
void aprsrx_rx_step(unsigned);
void integrated_rx_page(uint8_t *, struct overlay *);
void integrated_status_page(uint8_t *, struct overlay *);
void integrated_dashboard_page(uint8_t *, struct overlay *);
void aprs_beacon_reset(void);

#define COOKIE (*(volatile uint32_t *)0x1c3f0u)
#define CLOCK_STARTED (*(volatile uint8_t *)0x1c3f4u)
#define RXCTL (*(volatile uint8_t *)0x1b704u)
#define RXSTATE (*(volatile uint8_t *)0x1b705u)
#define RXFAULT (*(volatile uint8_t *)0x1b707u)
#define RUNNER ((volatile struct beacon_status_timed *)BEACON_STATUS_ADDR)
#define SERVICE ((struct aprs_service *)APRS_SERVICE_ADDR)

static uint8_t rd8(uint32_t a) __attribute__((noipa));
static uint8_t rd8(uint32_t a) { return *(volatile uint8_t *)a; }
static uint32_t rd32(uint32_t a) __attribute__((noipa));
static uint32_t rd32(uint32_t a) { return *(volatile uint32_t *)a; }

static void snapshot(void *ctx, struct aprs_service_input *out)
{
    unsigned side = aprs_owner;
    uint32_t hz = side < 2u ? rd32(0x670u + 0x20u * side) : 0;
    unsigned phase = RUNNER->base.phase;
    (void)ctx;
    out->now_ms = 0;
    out->clock_ok = (uint8_t)aprs_clock_read(&out->now_ms);
    out->tx_active = phase >= BEACON_PHASE_REQUEST && phase <= BEACON_PHASE_RELEASE;
    out->tx_due = (RUNNER->base.armed || (RUNNER->base.flags & (BEACON_MANUAL | BEACON_MESSAGE))) && phase == BEACON_PHASE_IDLE &&
        (RUNNER->base.flags & BEACON_READY);
    out->rx_eligible = side < 2u && !aprs_settings_busy() && RXCTL == 1 && !RXFAULT &&
        aprs_tuned(aprs_channel, hz) && rd8(0x122aau + 0x39u * side) == 0 &&
        (!RXSTATE || (running_band == side && running_channel == aprs_channel)) &&
        aprsrx_rx_available(side) &&
        !rd8(0x11d3bu) && !(rd8(0x12422u) & 0x80u) && !(rd8(0x675u) & 0x80u) && !(rd8(0x695u) & 0x80u) &&
        !(rd8(0x87213u) & 0x10u) && !(rd8(0xe686u) & 0xf1u) && !(rd8(0xe687u) & 0x40u);
}
static int rx_set(void *ctx, unsigned enabled)
{
    int ok;
    (void)ctx;
    ok = aprsrx_rx_set(enabled);
    if (ok && enabled) {
        running_band = aprs_owner;
        running_channel = aprs_channel;
    }
    if (ok) RXSTATE = enabled ? 1 : 0;
    return ok && !RXFAULT;
}
static void rx_step(void *ctx, unsigned budget) { (void)ctx; aprsrx_rx_step(budget); }
static void tx_step(void *ctx, uint32_t now, unsigned valid, unsigned permit)
{
    (void)ctx;
    if (permit == SERVICE_TX_ALLOWED && !aprsrx_rx_set(0))
        permit = SERVICE_TX_RESOURCE_FAULT;
    aprs_run_step_at(now, valid, permit);
    /* The legacy manual command path is deliberately not dispatched here. */
    *(volatile uint8_t *)0x1c440u = 0;
}
static const struct aprs_service_ops OPS = { snapshot, rx_set, rx_step, tx_step };

extern const uint8_t rx_data_load[] __asm__("__rx_data_load");
extern uint8_t rx_data_start[] __asm__("__rx_data_start");
extern uint8_t rx_data_end[] __asm__("__rx_data_end");
extern uint8_t rx_bss_start[] __asm__("__rx_bss_start");
extern uint8_t rx_bss_end[] __asm__("__rx_bss_end");

void integrated_reset(void)
{
    uint8_t *p;
    const uint8_t *src = rx_data_load;
    /* Called after QUICK check, before platform gate is published. Clear private state;
     * stage 2 settings load temporarily enables only DB2/DB3 reads. No P/E
     * commands occur here, and no stale peripheral snapshots are restored. */
    /* A warm restart can reach this hook without passing plat_entry. */
    ((volatile struct plat_pool *)PLAT_POOL)->spare[1] = 0;
    for (p = (uint8_t *)0x1c300u; p < (uint8_t *)0x1c400u; ++p) *p = 0;
    for (p = (uint8_t *)0x1b700u; p < (uint8_t *)0x1b780u; ++p) *p = 0;
    for (p = rx_data_start; p < rx_data_end; ++p) *p = *src++;
    for (p = rx_bss_start; p < rx_bss_end; ++p) *p = 0;
    aprs_owner = APRS_NONE;
    aprs_dial_owner = APRS_NONE;
    aprs_beacon_reset();
    aprsrx_init();
    aprs_settings_init();
#ifdef APRS_F_SWAP
    aprs_home_boot();
#endif
    aprs_service_init(SERVICE, &OPS, 0);
#ifdef COMPANION
    link_start((volatile uint8_t *)MOD_LO, &((volatile struct plat_pool *)PLAT_POOL)->spare[1]);
#endif
    COOKIE = 0x53564331u;
}

void integrated_tick(void)
{
    if (rd32(PLAT_POOL) != PLAT_MAGIC || COOKIE != 0x53564331u) return;
    if (!CLOCK_STARTED) { CLOCK_STARTED = aprs_clock_start() ? 1 : 2; }
    aprs_clock_heartbeat();
    aprs_service_step(SERVICE);
    {
        uint32_t now;
        if(aprs_clock_read(&now)) {
            if(RUNNER->base.phase==BEACON_PHASE_FAULT || SERVICE->rx==SERVICE_RX_FAULT) aprs_settings_abort();
            else aprs_settings_step(now,
            !RUNNER->base.armed && RUNNER->base.phase==BEACON_PHASE_IDLE && SERVICE->rx==SERVICE_RX_OFF &&
            !(rd8(0x12422u)&0x80u) && !rd8(0x11fddu));
        } else aprs_settings_abort();
    }
    aprs_ui_tick();
#ifdef COMPANION
    radio_set_tick();
#endif
}

void integrated_page(uint8_t *buf, struct overlay *o)
{
    uint8_t *r;
    uint16_t value[2];
    unsigned n, x = 0;
    integrated_status_page(buf, o);
    integrated_rx_page(buf, o);
    if (buf[PAGE_HDR + PAGE_COLS + 7] != 'C') return;
    r = buf + PAGE_HDR + PAGE_COLS * 3u;
    for (n = 0; n < PAGE_COLS; ++n) r[n] = ' ';
    value[0] = RUNNER->base.frames; value[1] = RUNNER->base.skipped;
    for (n = 0; n < 2; ++n) {
        const char *label = n ? " SKIP " : "TX ";
        char digits[5];
        unsigned k = 0;
        while (*label) r[x++] = (uint8_t)*label++;
        do { digits[k++] = (char)('0' + value[n] % 10u); value[n] /= 10u; } while (value[n]);
        while (k) r[x++] = (uint8_t)digits[--k];
    }
    integrated_dashboard_page(buf, o);
    aprs_ui_page(buf);
}
