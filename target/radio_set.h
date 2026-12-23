/* Tune, pick a memory or switch VFO/memory on one side, the way the stock
 * keypad does it (notes/APRS-DIAL.md "Entry from software"). */
#ifndef ID5100_RADIO_SET_H
#define ID5100_RADIO_SET_H
#include <stdint.h>

/* On the wire too (LINK_T_INPUT kind 3): never renumber. */
enum radio_set_what { RADIO_SET_HZ = 1, RADIO_SET_MEMORY = 2, RADIO_SET_MODE = 3,
                      RADIO_SET_BANK = 4, /* bank << 8 | channel in it */
                      RADIO_SET_LIST = 5  /* send every programmed memory from this one on */ };
enum { RADIO_MODE_VFO = 0, RADIO_MODE_MEMORY = 1 };
/* The values of LINK_IN_* (hardware/xiao-kiss/main/frames.h). */
enum { RADIO_SET_APPLIED = 0, RADIO_SET_UNAUTHORIZED = 1, RADIO_SET_BUSY = 2, RADIO_SET_REFUSED = 3 };

uint8_t radio_set(unsigned what, unsigned side, uint32_t value);
/* LINK_T_MEMORIES: from u16, next u16 (RADIO_LIST_END after the last), then per
 * programmed memory: number u16, bank (0 = A, 26+ = none), channel, Hz u32, name 16 B. */
enum { RADIO_LIST_END = 0xffff, RADIO_LIST_HEAD = 4, RADIO_LIST_ENTRY = 24, RADIO_LIST_MAX = 8 };
/* Foreground: runs the request the link module left in link_companion.h. */
void radio_set_tick(void);
#endif
