#ifndef ID5100_APRS_LIFECYCLE_H
#define ID5100_APRS_LIFECYCLE_H

#include <stdint.h>

enum aprs_phase {
    APRS_IDLE = 0,
    APRS_GATE,
    APRS_REQUEST_TX,
    APRS_WAIT_KEYED,
    APRS_ARM,
    APRS_STREAM,
    APRS_DRAIN,
    APRS_UNKEY,
    APRS_COOLDOWN,
    APRS_FAULT,
};

enum aprs_fault {
    APRS_FAULT_NONE = 0,
    APRS_FAULT_REQUEST,
    APRS_FAULT_KEY_TIMEOUT,
    APRS_FAULT_AUDIO,
    APRS_FAULT_ARM,
    APRS_FAULT_TX_LOST,
    APRS_FAULT_STALL,
    APRS_FAULT_DRAIN_TIMEOUT,
    APRS_FAULT_UNKEY_TIMEOUT,
};

#define APRS_REQUEST_TIMEOUT_MS 100u
#define APRS_KEY_TIMEOUT_MS 100u
#define APRS_DRAIN_TIMEOUT_MS 20u
#define APRS_UNKEY_TIMEOUT_MS 200u
#define APRS_COOLDOWN_MS 60000u
#define APRS_STALL_PASSES 5u
#define APRS_TONE_WINDOW_MS 1000u

/*
 * Explicit radio glue.  The offline module never writes DTMUTE, 0x11FF0,
 * 0x140A4-0x140A6, 0x140C4 or the per-band TX flag: every unresolved stock
 * action is one of these callbacks.  There is no unmute API and no callback
 * for PG3: DTMUTE has exactly one writer (FUN_FFF1B1F6) and is recomputed from
 * state each main-loop pass.  `gate` must therefore require:
 *
 *     fix valid / radio idle / tone free
 *     AND FFF1B11B() == 0
 *     AND (0xACFC == 0 OR (0x12429 & 0x40) == 0)
 *
 * i.e. no DV/data activity.  `start_tone` must call the stock, guarded tone
 * dispatcher FUN_FFF03264(id, 1, APRS_TONE_WINDOW_MS); `stop_tone` must call
 * the guarded stop FUN_FFF03212 (or FUN_FFF246B5), never write the tone bits.
 * See target/README.md and notes/APRS-TX.md.
 */
struct aprs_lifecycle_ops {
    int (*gate)(void *ctx);              /* fix + radio idle + tone gate */
    int (*band)(void *ctx);              /* stock band selector; -1 = none */
    int (*request_tx)(void *ctx);        /* FUN_FFF44506(1) guard */
    int (*tx_request_pending)(void *ctx);/* 0x11FF0 bits 1/2 */
    int (*tx_keyed)(void *ctx);          /* per-band TX flag bit 7 */
    int (*tx_lost)(void *ctx);           /* flag lost while armed */
    int (*start_tone)(void *ctx, uint32_t duration_ms); /* FUN_FFF03264(id,1,dur) */
    void (*stop_tone)(void *ctx);        /* FUN_FFF03212 / FUN_FFF246B5 */
    int (*arm)(void *ctx, uint8_t band); /* aprs_fixed_begin(band) */
    int (*is_armed)(void *ctx);          /* state magic + active */
    int (*is_done)(void *ctx);           /* refill finished */
    uint32_t (*isr_count)(void *ctx);    /* refill liveness */
    void (*abort)(void *ctx);            /* aprs_fixed_abort() */
    void (*unkey)(void *ctx);            /* FUN_FFF44506(0) guard */
    uint32_t (*now_ms)(void *ctx);
};

struct aprs_lifecycle {
    const struct aprs_lifecycle_ops *ops;
    void *ctx;
    enum aprs_phase phase;
    enum aprs_fault fault;
    uint8_t band;
    uint8_t trigger;
    uint8_t fault_latched;
    uint8_t stall_passes;
    uint8_t unkey_sent;
    uint16_t attempts;
    uint32_t deadline_ms;
    uint32_t cooldown_until_ms;
    uint32_t last_isr_count;
};

void aprs_lifecycle_init(struct aprs_lifecycle *lc,
                         const struct aprs_lifecycle_ops *ops, void *ctx);
void aprs_lifecycle_kick(struct aprs_lifecycle *lc);
void aprs_lifecycle_tick(struct aprs_lifecycle *lc);
const char *aprs_phase_name(enum aprs_phase phase);
const char *aprs_fault_name(enum aprs_fault fault);

#endif
