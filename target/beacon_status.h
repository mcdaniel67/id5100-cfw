/* Shared status block for the autonomous runner (0x1C310).
 *
 * One definition, two readers: `target/beacon_run.c` (the cave) owns and writes
 * it; a RAM status module (the platform lane's `target/modules/status`) reads
 * it to draw the front panel. Nothing else may write it.
 *
 * Rules that keep the two sides compatible:
 *   - magic is written last on first use and cleared by aprs_beacon_reset;
 *   - every field is big-endian, naturally aligned, and only ever grows at the
 *     end of the struct;
 *   - a reader must check `magic` and `rev` before trusting anything else;
 *   - `rev` increments when a field changes meaning, not when one is added.
 *
 * 0x1C304..0x1C3FF is free in the version-2 pool (baud parameter ends 0x1C2F3,
 * struct plat_tick is four bytes at 0x1C300, the fixed beacon state starts at
 * 0x1C400). 0x1C420 is NOT free: it runs into the beacon command byte 0x1C440.
 */
#ifndef ID5100_BEACON_STATUS_H
#define ID5100_BEACON_STATUS_H

#include <stdint.h>

#define BEACON_STATUS_ADDR 0x0001c310u
#define BEACON_STATUS_MAGIC 0x52554e31u /* "RUN1" */
#define BEACON_STATUS_REV 2u

/* phase */
#define BEACON_PHASE_IDLE 0u
#define BEACON_PHASE_REQUEST 1u
#define BEACON_PHASE_ROUTE 2u
#define BEACON_PHASE_STREAM 3u
#define BEACON_PHASE_RELEASE 4u
#define BEACON_PHASE_FAULT 5u

/* fault */
#define BEACON_FAULT_NONE 0u
#define BEACON_FAULT_KEY 1u
#define BEACON_FAULT_ROUTE 2u
#define BEACON_FAULT_TX_LOST 3u
#define BEACON_FAULT_STALL 4u
#define BEACON_FAULT_DEADLINE 5u
#define BEACON_FAULT_ARM 6u

/* flags */
#define BEACON_FLAG_FREQ_GATE 0x0001u  /* slot gated on the operating frequency */
#define BEACON_FLAG_BUSY_GATE 0x0002u  /* slot gated on the channel being clear */
#define BEACON_FLAG_LAST_FREQ 0x0004u  /* last slot was skipped by the freq gate */
#define BEACON_FLAG_LAST_BUSY 0x0008u  /* last slot was skipped by the busy gate */

struct beacon_status {
    /* --- rev 1 ------------------------------------------------------------ */
    uint32_t magic;        /* BEACON_STATUS_MAGIC, written last */
    uint32_t passes;       /* runner steps since boot (~1216/s measured) */
    uint32_t armed;        /* 0 = disarmed, else the pass it was armed */
    uint32_t next_slot;    /* pass of the next beacon; countdown = next - passes */
    uint32_t started;      /* pass the current phase began */
    uint32_t last_isr;     /* aprs_state.isr_count at the last change */
    uint16_t frames;       /* completed bursts */
    uint16_t skipped;      /* slots skipped, any reason */
    uint8_t phase;         /* BEACON_PHASE_* */
    uint8_t fault;         /* BEACON_FAULT_* */
    uint8_t key;           /* held key id at 0x12047 */
    uint8_t key_acted;     /* 1 once this hold has been acted on */
    uint16_t held;         /* passes the current key has been held */
    uint16_t stall;        /* consecutive passes without a refill ISR */
    /* --- rev 2 ------------------------------------------------------------ */
    uint16_t skipped_freq; /* slots skipped: wrong frequency / not analog FM */
    uint16_t skipped_busy; /* slots skipped: channel busy */
    uint32_t interval;     /* slot interval in passes (for a countdown) */
    uint32_t freq_hz;      /* frequency the gates require, 0 = gate disabled */
    uint16_t flags;        /* BEACON_FLAG_* */
    uint8_t last_skip_freq;/* 1 when the last skip was the frequency gate */
    uint8_t last_skip_busy;/* 1 when the last skip was the busy gate */
    uint16_t rev;          /* BEACON_STATUS_REV, written with magic */
    uint16_t reserved;
};
typedef char assert_beacon_status_fits[(sizeof(struct beacon_status) <= 0xF0) ? 1 : -1];

#endif
