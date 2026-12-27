/* Tune, pick a memory or switch VFO/memory on one side, the way the stock
 * keypad does it (notes/APRS-DIAL.md "Entry from software"). */
#ifndef ID5100_RADIO_SET_H
#define ID5100_RADIO_SET_H
#include <stdint.h>

/* On the wire too (LINK_T_INPUT kind 3): never renumber. */
enum radio_set_what { RADIO_SET_HZ = 1, RADIO_SET_MEMORY = 2, RADIO_SET_MODE = 3,
                      RADIO_SET_BANK = 4, /* bank << 8 | channel in it */
                      RADIO_SET_LIST = 5, /* send every programmed memory from this one on */
                      RADIO_SET_POWER = 6,   /* 0 low, 1 mid, 2 high */
                      RADIO_SET_DUPLEX = 7,  /* 0 off, 1 minus, 2 plus */
                      RADIO_SET_TONE = 8,    /* enum below */
                      RADIO_SET_SKIP = 9,    /* 0 off, 1 skip, 2 PSKIP; memory mode */
                      RADIO_SET_SCAN = 10,   /* 0 stop, 1 start */
                      RADIO_SET_MONITOR = 11, /* 0 off, 1 on */
                      RADIO_SET_VOLUME = 12, /* 0-32, stock's own steps */
                      RADIO_SET_SQUELCH = 13, /* 0-32 */
                      RADIO_SET_OPER = 14,   /* enum below */
                      RADIO_SET_TONE_VALUE = 15, /* RADIO_TONE_* << 8 | index in stock's list */
                      RADIO_SET_SETTINGS = 16, /* send the menu settings from this id on */
                      RADIO_SET_STEP = 17, /* VFO mode: stock's step index, 14 = Auto (air band) */
                      RADIO_SET_SETTING = 18, /* menu setting id << 8 | value; the side is ignored */
                      RADIO_SET_RECORD = 19, /* send one memory whole, empty or not */
                      RADIO_SET_EDIT = 20    /* one step of storing a memory; the side is the step, RADIO_EDIT_* */ };
/* Storing takes every step, in any order between the first and the last. Nothing
 * is written until STORE or CLEAR, and then only if the memory still is what the
 * phone was shown (SEEN: radio_crc of the LINK_T_RECORD body it got) and, for
 * STORE, if the fields arrived whole (radio_crc of the 36 bytes of steps 1-8 and
 * the number, in struct order). */
enum { RADIO_EDIT_BEGIN = 0,  /* memory << 16 | SEEN */
       RADIO_EDIT_HZ = 1, RADIO_EDIT_OFFSET = 2,
       RADIO_EDIT_FIELDS = 3, /* enum below */
       RADIO_EDIT_NAME = 4,   /* and 5, 6, 7: four characters each */
       RADIO_EDIT_PLACE = 8,  /* skip (0, 1, 2 PSKIP) << 16 | bank << 8 | channel in it; bank and channel 255: none */
       RADIO_EDIT_STORE = 9,  /* crc of the fields */
       RADIO_EDIT_CLEAR = 10, /* crc of the number alone */
       RADIO_EDIT_STEPS = 8 };
/* RADIO_EDIT_FIELDS: mode << 28 | duplex << 26 | tone << 22 | TONE index << 16 |
 * TSQL index << 8 | DTCS index. Tone is the record's own 0-11 (RADIO_REC_*). */
enum { RADIO_REC_TONE = 1, RADIO_REC_TSQL = 3, RADIO_REC_DTCS = 5 };
static inline uint16_t radio_crc(const uint8_t *p, unsigned n)
{
    uint16_t c = 0xffffu;
    while (n--) {
        unsigned i;
        c ^= *p++;
        for (i = 0; i < 8u; ++i) c = (uint16_t)(c >> 1 ^ (c & 1u ? 0x8408u : 0u));
    }
    return c;
}
/* LINK_T_RECORD: number u16, bank, channel, flags, then the first 27 bytes of the stored
 * record (notes/APRS-DIAL.md), zero when empty. */
enum { RADIO_RECORD_LEN = 32, RADIO_RECORD_RAW = 5, RADIO_RECORD_EMPTY = 1, RADIO_RECORD_SKIP = 2, RADIO_RECORD_PSKIP = 4 };
/* DV (5) is refused: with GPS Auto TX set, DV can transmit by itself. */
enum { RADIO_OPER_FM = 0, RADIO_OPER_FMN = 1, RADIO_OPER_AM = 3, RADIO_OPER_AMN = 4 };
enum { RADIO_LEVEL_MAX = 32 };
enum { RADIO_TONE_OFF = 0, RADIO_TONE_TONE = 1, RADIO_TONE_TSQL = 2, RADIO_TONE_DTCS = 3 };
enum { RADIO_MODE_VFO = 0, RADIO_MODE_MEMORY = 1 };
/* The values of LINK_IN_* (hardware/xiao-kiss/main/frames.h). */
enum { RADIO_SET_APPLIED = 0, RADIO_SET_UNAUTHORIZED = 1, RADIO_SET_BUSY = 2, RADIO_SET_REFUSED = 3,
       /* STORE and CLEAR only: stock was told to write, and what the radio holds now is not what was
        * asked. REFUSED there means nothing was written. 7, because an older XIAO names a result by
        * its low two bits: it goes on saying refused. */
       RADIO_SET_UNVERIFIED = 7 };

uint8_t radio_set(unsigned what, unsigned side, uint32_t value);
/* LINK_T_MEMORIES: from u16, next u16 (RADIO_LIST_END after the last), then the
 * programmed memory in between, if any: number u16, bank (0 = A, 26+ = none), channel, Hz u32, name 16 B. */
/* LINK_T_SETTINGS has the same head, then a u16 per setting id: the stored option
 * index or number, 0 where the menu has nothing plain to read. */
enum { RADIO_SETTINGS = 256, RADIO_SETTINGS_PAGE = 12 };
enum { RADIO_LIST_END = 0xffff, RADIO_LIST_HEAD = 4, RADIO_LIST_ENTRY = 24 };
/* May the phone change this menu setting? Display, sound, speech, units and scan
 * timers; nothing about transmitting, PTT, keys, GPS or Bluetooth. */
int radio_setting_editable(unsigned id);
/* Foreground: runs the request the link module left in link_companion.h. */
void radio_set_tick(void);
#endif
