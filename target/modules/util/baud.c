/* SCI5 baud switch, run from the debug channel (`tools/dbg.py baud N`).
 * Reads the new BRR from pool word 0x1C2F0 (protocol v2 layout) (written first by the
 * host), stops TE/RE, writes BRR5, waits >1 bit time, restarts. Runs inside
 * dbg_on_byte, before our reply is built, so the reply goes out at the new
 * rate. A power-cycle restores the stock rate (stock init). */
#include <stdint.h>

#define SCR5   (*(volatile uint8_t *)0x0008826Au)
#define BRR5   (*(volatile uint8_t *)0x00088269u)
#define PARAM  (*(volatile uint8_t *)0x0001C2F0u)

__attribute__((section(".text.entry")))
uint32_t util_entry(void)
{
    uint8_t brr = PARAM, scr = SCR5;
    volatile uint32_t spin;
    if (brr == 0 || brr > 0x9F) return 0xFFFFFFFFu;     /* 4800..153600 only */
    SCR5 = (uint8_t)(scr & ~0x30u);                      /* TE, RE off */
    BRR5 = brr;
    for (spin = 0; spin < 2000; spin++) { }              /* >1 bit at 100 MHz */
    SCR5 = scr;                                          /* TE, RE (and RIE/TIE) back */
    return brr;
}
