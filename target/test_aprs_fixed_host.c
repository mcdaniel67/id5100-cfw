#include <stdio.h>
#include <stdlib.h>

#include "aprs_fixed.h"
#include "generated/fixed_beacon.h"

int main(void)
{
    struct aprs_state state;
    uint16_t output[APRS_SAMPLES_PER_REFILL];
    unsigned calls = 0;

    aprs_state_begin(&state, APRS_FIXED_SYMBOL_COUNT,
                     APRS_TPU8_STOCK_TGRA, APRS_TPU3_STOCK_TGRA, 0);
    while (!state.done) {
        size_t written;

        aprs_refill(&state, output, aprs_fixed_symbols);
        written = fwrite(output, sizeof(output[0]), APRS_SAMPLES_PER_REFILL,
                         stdout);
        if (written != APRS_SAMPLES_PER_REFILL)
            return 2;
        if (++calls > APRS_FIXED_SYMBOL_COUNT * 16u)
            return 3;
    }
    if (state.symbol_index != APRS_FIXED_SYMBOL_COUNT ||
        state.samples_in_symbol != 0 ||
        state.isr_count != APRS_FIXED_SYMBOL_COUNT * 16u ||
        state.magic != APRS_MAGIC)
        return 4;
    return 0;
}
