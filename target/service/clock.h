/* CMT0 100 Hz service clock and foreground dead-man. */
#ifndef ID5100_SERVICE_CLOCK_H
#define ID5100_SERVICE_CLOCK_H
#include <stdint.h>
#define APRS_CLOCK_ADDR 0x0001c380u
#define APRS_CLOCK_MAGIC 0x434c4b31u
#define APRS_CLOCK_PERIOD_MS 10u
struct aprs_clock_state {
    uint32_t magic;
    volatile uint32_t ms;
    uint16_t saved_control, saved_count, saved_compare;
    uint8_t saved_priority, saved_select;
    uint32_t module_was_stopped;
    /* Foreground dead-man, all in 10 ms ticks. The IRQ counts ticks since the
     * last foreground heartbeat; max_* are diagnostics, cleared at clock start. */
    volatile uint16_t since_heartbeat;
    uint16_t max_gap, max_keyed_gap;
};
/* Keyed (12422 bit 7 or band sequencer stepping) with no foreground pass for
 * this long forces the stock watchdog reset; boot then comes up disarmed. */
#define APRS_DEADMAN_TICKS 100u
int aprs_clock_start(void); /* after platform gate, only with installed CMT0 dispatch */
void aprs_clock_irq(void); /* normal ABI: resident boot dispatcher owns RTE */
int aprs_clock_read(uint32_t *now_ms);
void aprs_clock_heartbeat(void); /* foreground, once per main-loop pass */
void aprs_clock_stop(void);
#endif
