#ifndef ID5100_APRS_FIXED_H
#define ID5100_APRS_FIXED_H

#include <stdint.h>

#define APRS_CAVE_START 0xfffcdd00u
#define APRS_CAVE_END 0xffffbf00u
#ifndef APRS_STATE_ADDRESS
#define APRS_STATE_ADDRESS 0x0000c2c4u
#endif
#define APRS_BUFFER_A_ADDRESS 0x0000c2a4u
#define APRS_BUFFER_B_ADDRESS 0x0000c2b4u
#define APRS_TPU3_TGRA_ADDRESS 0x00088148u
#define APRS_TPU3_STOCK_TGRA 189u
#define APRS_TPU3_BURST_TGRA 39u
#define APRS_TPU8_TGRA_ADDRESS 0x000881a8u
#define APRS_TPU8_STOCK_TGRA 379u
#define APRS_TPU8_BURST_TGRA 79u
#define APRS_SAMPLES_PER_SYMBOL 128u
#define APRS_SAMPLES_PER_REFILL 8u
#define APRS_PHASE_MARK 512u
#define APRS_PHASE_SPACE 939u
#define APRS_DAC_CENTER 0x0200u
#define APRS_MAGIC 0x41505253u
#define APRS_MAX_BAND 4u
#define APRS_TX_FLAG_BASE 0x00000675u
#define APRS_TX_FLAG_STRIDE 0x20u
#define APRS_TX_FLAG_BIT 0x80u

/* RAM API record.  aprs_beacon_reset() republishes it on every boot, before
 * the platform magic, so a RAM module calls cave code without pinning
 * addresses that move between builds.  magic is written last. */
#define BEACON_API_ADDR 0x0001c450u
#define BEACON_API_MAGIC 0x41504958u /* "APIX" */
#define BEACON_API_REV 1u
#define BEACON_API_DYNAMIC 0x0001u

struct beacon_api {
    uint32_t magic;
    uint16_t rev;
    uint16_t flags;
    uint32_t fixed_begin;
    uint32_t ready;
    uint32_t begin;
    uint32_t abort;
};

struct aprs_state {
    uint32_t symbol_index;
    uint32_t isr_count;
    uint16_t phase;
    uint16_t samples_in_symbol;
    uint16_t symbol_count;
    uint16_t saved_tgra;
    uint8_t active;
    uint8_t done;
    uint8_t half;
    uint8_t draining;
    uint32_t magic;
    uint16_t saved_tpu3_tgra;
    uint8_t tx_lost;
    uint8_t band;
    uint8_t lifecycle_phase;
    uint8_t lifecycle_fault;
    uint8_t last_isr_low;
    uint8_t stall_passes;
};

void aprs_state_begin(struct aprs_state *state, uint16_t symbol_count,
                      uint16_t saved_tgra, uint16_t saved_tpu3_tgra,
                      uint8_t band);
int aprs_refill(struct aprs_state *state, uint16_t output[8],
                const uint8_t *packed_symbols);
int aprs_fixed_begin(uint8_t band);
void aprs_fixed_abort(void);
/* Staged-packet API: ready() revalidates the slot against live stock RAM,
 * begin() starts it.  A fixed-only build returns 0 from both. */
int aprs_dynamic_ready(void);
int aprs_dynamic_begin(uint8_t band);
#ifdef INTEGRATED_BUILD
int aprs_dynamic_begin_fresh(uint8_t band);
#endif
void aprs_ptt_poc_step(void);

#endif
