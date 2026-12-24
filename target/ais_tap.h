/* AIS bursts from the receiver (aprsrx.c) to the link module (link0.c), which passes them to the XIAO to decode
 * (hardware/xiao-kiss/main/ais_burst.h). While a ship channel is on, the store of received frames is not
 * used, and a burst is recorded there: AIS_TAP_N samples of 8 bits, a ring whose oldest is at `start`.
 * All foreground. The receiver sets `ready`; the link module clears it when the burst is out. */
#ifndef AIS_TAP_H
#define AIS_TAP_H
#include <stdint.h>
#define AIS_TAP_ADDR 0x0001B770u            /* zeroed at start-up with the receiver block below it */
#define AIS_TAP_N 1280u                     /* 33 ms at 38400/s; a burst is 27 */
#define AIS_TAP_CHUNK 256u
#define AIS_TAP_PRE 480u                    /* kept from before the signal rises: the converter's reading lags */
#define AIS_TAP_RISE 70u                    /* signal counts above the channel's own noise */
struct ais_tap {
    uint32_t addr;                          /* 0: no ship channel */
    uint16_t id, start;
    uint8_t ready, side;
    uint16_t signal;                        /* strongest reading during the burst */
    uint16_t missed, spare;                 /* bursts that came while one was still waiting */
};
typedef char ais_tap_size[sizeof(struct ais_tap) == 16u ? 1 : -1];
#endif
