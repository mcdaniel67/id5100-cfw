#include "aprs_fixed.h"

typedef char assert_state_is_32_bytes[(sizeof(struct aprs_state) == 32) ? 1 : -1];

static const int8_t sine64[64] = {
     0,   6,  12,  19,  24,  30,  36,  41,
    45,  49,  53,  56,  59,  61,  63,  64,
    64,  64,  63,  61,  59,  56,  53,  49,
    45,  41,  36,  30,  24,  19,  12,   6,
     0,  -6, -12, -19, -24, -30, -36, -41,
   -45, -49, -53, -56, -59, -61, -63, -64,
   -64, -64, -63, -61, -59, -56, -53, -49,
   -45, -41, -36, -30, -24, -19, -12,  -6,
};

static unsigned symbol_at(const uint8_t *packed, uint32_t index)
{
    return (packed[index >> 3] >> (index & 7u)) & 1u;
}

void aprs_state_begin(struct aprs_state *state, uint16_t symbol_count,
                      uint16_t saved_tgra, uint16_t saved_tpu3_tgra,
                      uint8_t band)
{
    volatile struct aprs_state *published = state;
    published->active = 0;
    published->symbol_index = 0;
    published->isr_count = 0;
    published->phase = 0;
    published->samples_in_symbol = 0;
    published->symbol_count = symbol_count;
    published->saved_tgra = saved_tgra;
    published->saved_tpu3_tgra = saved_tpu3_tgra;
    published->done = 0;
    published->half = 0;
    published->draining = 0;
    published->tx_lost = 0;
    published->band = band;
    published->magic = APRS_MAGIC; /* "APRS" in RX big-endian data order. */
    published->lifecycle_phase = 0;
    published->lifecycle_fault = 0;
    published->last_isr_low = 0;
    published->stall_passes = 0;
    /* This byte is written last: the ISR cannot observe partial state. */
    published->active = 1;
}

int aprs_refill(struct aprs_state *state, uint16_t output[8],
                const uint8_t *packed_symbols)
{
    unsigned i;

    for (i = 0; i < APRS_SAMPLES_PER_REFILL; ++i) {
        unsigned level;
        unsigned increment;

        if (state->symbol_index >= state->symbol_count) {
            output[i] = APRS_DAC_CENTER;
            state->done = 1;
            continue;
        }

        level = symbol_at(packed_symbols, state->symbol_index);
        increment = level ? APRS_PHASE_MARK : APRS_PHASE_SPACE;
        output[i] = (uint16_t)(APRS_DAC_CENTER + sine64[state->phase >> 10]);
        state->phase = (uint16_t)(state->phase + increment);

        ++state->samples_in_symbol;
        if (state->samples_in_symbol == APRS_SAMPLES_PER_SYMBOL) {
            state->samples_in_symbol = 0;
            ++state->symbol_index;
        }
    }
    if (state->symbol_index >= state->symbol_count)
        state->done = 1;
    ++state->isr_count;
    return state->done != 0;
}
