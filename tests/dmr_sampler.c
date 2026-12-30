/* Send synthetic ADC conversions through the actual integrated service drain.
 * stdin: big-endian 10-bit samples in 16-bit words. stdout: one recorder clip. */
#include <assert.h>
#include <stdio.h>
#define INTEGRATED_BUILD
#define MODULE_NO_HEADER
#define APRSRX_MMIO_TEST
#define DMR_CAPTURE
#include "../target/modules/aprsrx/aprsrx.c"

_Alignas(4) uint8_t aprsrx_test_mmio[0x90000];
uint8_t aprs_owner, aprs_channel;

static void feed(unsigned n, int warmup)
{
    uint16_t start = BLK->widx;
    for (unsigned i = 0; i < n; ++i) {
        int value = 310;
        if (!warmup) {
            int hi = getchar();
            int lo = getchar();
            assert(hi >= 0 && hi <= 3 && lo >= 0);
            value = hi * 256 + lo;
        }
        RING[(start+i) % RING_N] = (uint16_t)value;
    }
    REG32(D3 + 8) -= n;
    REG32(D2 + 4) = RING_ADDR + 2 * ((start+n) % RING_N);
    aprsrx_rx_step(17);
    aprsrx_rx_step(n);
}

int main(void)
{
    aprsrx_init();
    aprs_channel = 5;
    assert(aprsrx_rx_set(1));
    for (unsigned i=0; i<16; ++i) feed(64, 1);
    assert(BLK->lvl_mean == 310 && BLK->cap_state == DMR_IDLE);
    BLK->cap_thr = DMR_REQUEST;
    for (unsigned i=0; i<40; ++i) feed(64, 0);
    assert(BLK->cap_state == DMR_READY && BLK->cap_count == 1 && !BLK->overruns);
    return fwrite(D.slot, 1, DMR_SAMPLES, stdout) != DMR_SAMPLES;
}
