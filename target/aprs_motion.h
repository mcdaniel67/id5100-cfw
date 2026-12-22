/* Own ground speed and course from measured fixes: written by the UI's fix
 * sampler, read by the beacon runner for SmartBeaconing. Lives in the history
 * reservation's tail, so neither side owns the other's state. */
#ifndef ID5100_APRS_MOTION_H
#define ID5100_APRS_MOTION_H
#include <stdint.h>
#define APRS_MOTION_ADDR 0x0001cfe0u
#define APRS_MOTION_WINDOW_MS 8000u  /* fixes this far apart make one estimate */
#define APRS_MOTION_FRESH_MS 20000u
#define APRS_MOTION_SLOW 4u          /* knots: below this we are stopped */
#define APRS_NO_COURSE 0xffffu
struct aprs_motion {
    uint32_t at, base_at;            /* last estimate; time of the base fix, 0 none */
    int32_t latitude, longitude;     /* base fix, thousandths of an arcminute */
    uint16_t speed_knots, course;    /* course 1..360 */
    uint16_t tx_course;              /* course at our last beacon, or APRS_NO_COURSE */
    uint8_t valid, reserved;
};
typedef char aprs_motion_fits[sizeof(struct aprs_motion) <= 0x20u ? 1 : -1];
#endif
