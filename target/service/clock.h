/* Candidate CMT0 clock; offline tested, not live-qualified or installed. */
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
};
int aprs_clock_start(void); /* after platform gate, only with installed CMT0 dispatch */
void aprs_clock_irq(void); /* normal ABI: resident boot dispatcher owns RTE */
int aprs_clock_read(uint32_t *now_ms);
void aprs_clock_stop(void);
#endif
