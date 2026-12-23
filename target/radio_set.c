#include <stddef.h>
#include "link_companion.h"
#include "link_msg.h"
#include "radio_set.h"

/* Every stock routine takes (value..., side) and returns in r1. They run from
 * the foreground loop, as here. */
#ifdef RADIO_SET_HOST_TEST
extern uint8_t radio_test_ram[];
uint32_t radio_test_call(uint32_t fn, uint32_t a, uint32_t b, uint32_t c);
void radio_test_eeprom(uint32_t at, uint8_t *to, uint32_t n);
#define EEPROM_READ radio_test_eeprom
#define RD8(a) radio_test_ram[a]
#define WR8(a, v) (radio_test_ram[a] = (v))
#define CALL(fn, a, b, c) radio_test_call(fn, a, b, c)
#else
static __attribute__((noipa)) uint8_t rd(uint32_t a) { return *(volatile uint8_t *)a; }
#define RD8(a) rd(a)
#define WR8(a, v) (*(volatile uint8_t *)(a) = (v))
#define EEPROM_READ ((uint32_t (*)(uint32_t, uint8_t *, uint32_t))0xfff1f08cu)
#define CALL(fn, a, b, c) (((uint32_t (*)(uint32_t, uint32_t, uint32_t))(fn))(a, b, c))
#endif

#define MODE_OF       0xfff26e87u /* 1 VFO, 2 memory, 0/3/4 call, DR, weather */
#define BANK_MODE     0xfff26f32u
#define SET_MEMORY    0xfff272b5u /* (n, side) */
#define OPEN_BANK     0xfff2732cu /* (bank, side) */
#define SET_BANK_LAST 0xfff27308u /* (channel, bank, side): where the bank reopens */
#define LOAD_MEMORY   0xfff3c992u /* (side): work record, tune */
#define SHOW_1        0xfff0a5a1u
#define SHOW_2        0xfff0a63eu
#define GO_MEMORY     0xfff3e298u /* (n, side): memory mode, no bank */
#define SWITCH_MODE   0xfff3c690u /* (0 VFO | 1 memory as last used, side) */
#define OUT_OF_RANGE  0xfff60e0cu /* (hz): 0 = the receiver covers it */
#define BAND_OF       0xfff27ea5u /* (hz) */
#define STEP_CLASS    0xfff29bf2u /* (hz, band) */
#define VFO_ENTRY     0xfff3d6ceu /* (hz, step class, side) */
#define VFO_CHANGED   0xfff60f17u /* (side, 1) */
#define VFO_SAVE      0xfff27a46u /* (side) */
#define REDRAW        0xfff1415fu
#define TX_POWER      0xfff2802au /* (0 low | 1 mid | 2 high, side): stored per VHF/UHF */
#define OPER_MODE     0xfff2723au /* (side): 0 FM, 1 FM-N */
#define TONE_CHANGED  0xfff46fabu /* (side) */
#define MEMORY_NUMBER 0xfff2728bu /* (side) */
#define SKIP_SET      0xfff27492u /* (0 off | 1 skip | 2 PSKIP, memory): stock stores it */
#define SCAN_START    0xfff50328u /* (side): 0 = started */
#define SCAN_STOP     0xfff502f2u /* (side) */
#define MONITOR_ON    0xfff39f24u /* (0, side) */
#define MONITOR_OFF   0xfff3a0c7u /* (side) */
#define WORK          0x122a1u    /* working record, 57 bytes per side */
#define SKIP_MAP      0x103e2u    /* bit set: memory skipped */
#define PSKIP_MAP     0x1045fu
#define MEMORIES      1000u
#define BANKS         26u
#define EMPTY_MAP     0x10364u    /* bit set: memory not programmed */
#define BANK_TABLE    0x104dcu    /* per memory: flags << 5 | bank, channel in it */

/* What stock checks before it lets a knob change the frequency. */
static int stock_busy(unsigned side)
{
    static const uint32_t none[] = {
        0xfff117adu, 0xfff5bde1u, 0xfff464d0u, 0xfff292a3u, 0xfff52235u, 0xfff0cbb1u, /* scan, entry, setup screens */
    };
    unsigned i;
    if ((RD8(0x12422u) & 0x80u) || RD8(0x11fddu)) return 1;          /* transmitting */
    if (RD8(0xce9u) != 3u && RD8(0xce9u) != 4u) return 1;            /* not the Home screen */
    if (RD8(0x11040u) || RD8(0x13983u) || RD8(0x13984u)) return 1;
    for (i = 0; i < sizeof none / sizeof *none; ++i)
        if (CALL(none[i], 0, 0, 0)) return 1;
    return CALL(0xfff4e6c6u, side, 0, 0) || CALL(0xfff4e6edu, side, 0, 0);
}

static uint8_t set_hz(unsigned side, uint32_t hz)
{
    uint32_t band;
    if (hz < 100000000u || hz > 999999999u || (hz % 5000u && hz % 6250u) || CALL(OUT_OF_RANGE, hz, 0, 0))
        return RADIO_SET_REFUSED;
    if (CALL(MODE_OF, side, 0, 0) != 1u) CALL(SWITCH_MODE, RADIO_MODE_VFO, side, 0);
    if (CALL(MODE_OF, side, 0, 0) != 1u) return RADIO_SET_REFUSED;
    band = CALL(BAND_OF, hz, 0, 0);
    CALL(VFO_ENTRY, hz, CALL(STEP_CLASS, hz, band, 0), side);
    CALL(VFO_CHANGED, side, 1, 0);
    CALL(VFO_SAVE, side, 0, 0);
    CALL(REDRAW, 0, 0, 0);
    return RADIO_SET_APPLIED;
}

static uint8_t set_memory(unsigned side, uint32_t n)
{
    if (n >= MEMORIES || (RD8(EMPTY_MAP + n / 8u) >> (n & 7u) & 1u)) return RADIO_SET_REFUSED;
    if (CALL(MODE_OF, side, 0, 0) != 2u) CALL(SWITCH_MODE, RADIO_MODE_MEMORY, side, 0);
    if (CALL(MODE_OF, side, 0, 0) != 2u) return RADIO_SET_REFUSED;
    if (CALL(BANK_MODE, side, 0, 0)) {
        uint32_t bank = RD8(BANK_TABLE + 2u * n) & 0x1fu;
        if (bank >= BANKS) {             /* in no bank: only plain memory mode can show it */
            CALL(GO_MEMORY, n, side, 0);
            return RADIO_SET_APPLIED;
        }
        if (bank != RD8(0x12335u + side)) CALL(OPEN_BANK, bank, side, 0);
        CALL(SET_BANK_LAST, RD8(BANK_TABLE + 2u * n + 1u), bank, side);
    }
    CALL(SET_MEMORY, n, side, 0);
    CALL(LOAD_MEMORY, side, 0, 0);
    CALL(SHOW_1, side, 0, 0);
    CALL(SHOW_2, side, 0, 0);
    return RADIO_SET_APPLIED;
}

static uint8_t set_bank(unsigned side, uint32_t value)
{
    uint32_t n;
    if (value >> 8 >= BANKS) return RADIO_SET_REFUSED;
    for (n = 0; n < MEMORIES; ++n)
        if ((RD8(BANK_TABLE + 2u * n) & 0x1fu) == value >> 8 && RD8(BANK_TABLE + 2u * n + 1u) == (value & 0xffu) &&
            !(RD8(EMPTY_MAP + n / 8u) >> (n & 7u) & 1u))
            return set_memory(side, n);
    return RADIO_SET_REFUSED;
}

static int scanning(void) { return RD8(0xa92u) || RD8(0xa93u); }

/* Duplex and tone: the same bits the stock quick pop-ups write, then their save
 * (which only keeps VFO settings; in memory mode it is temporary, as stock). */
static uint8_t set_record(unsigned what, unsigned side, uint32_t value)
{
    static const uint8_t tone[] = {0, 1, 3, 5}; /* stock: off, TONE, TSQL, DTCS */
    uint32_t rec = WORK + 57u * side, mode = CALL(MODE_OF, side, 0, 0);
    if (mode != 1u && mode != 2u && mode != 4u) return RADIO_SET_REFUSED;  /* VFO, memory, call */
    if (what == RADIO_SET_DUPLEX) {
        if (value > 2u) return RADIO_SET_REFUSED;
        WR8(rec + 12u, (uint8_t)((RD8(rec + 12u) & ~0x0cu) | value << 2));
        CALL(VFO_SAVE, side, 0, 0);
    } else {
        if (value > RADIO_TONE_DTCS || CALL(OPER_MODE, side, 0, 0) > 1u) return RADIO_SET_REFUSED; /* FM only */
        WR8(rec + 14u, (uint8_t)((RD8(rec + 14u) & 0xf0u) | tone[value]));
        CALL(VFO_SAVE, side, 0, 0);
        CALL(TONE_CHANGED, side, 0, 0);
    }
    CALL(REDRAW, 0, 0, 0);
    return RADIO_SET_APPLIED;
}

static uint8_t set_skip(unsigned side, uint32_t value)
{
    uint32_t n, at, bit, now;
    if (value > 2u || CALL(MODE_OF, side, 0, 0) != 2u) return RADIO_SET_REFUSED;
    n = CALL(MEMORY_NUMBER, side, 0, 0) & 0xffffu;
    if (n >= MEMORIES || (RD8(EMPTY_MAP + n / 8u) >> (n & 7u) & 1u)) return RADIO_SET_REFUSED;
    at = n / 8u;
    bit = 1u << (n & 7u);
    now = RD8(PSKIP_MAP + at) & bit ? 2u : RD8(SKIP_MAP + at) & bit ? 1u : 0u;
    if (now != value) {                /* stock writes it to EEPROM: only on a change */
        CALL(SKIP_SET, value, n, 0);
        CALL(REDRAW, 0, 0, 0);
    }
    return RADIO_SET_APPLIED;
}

static uint8_t set_monitor(unsigned side, uint32_t value)
{
    if (value > 1u) return RADIO_SET_REFUSED;
    if ((uint32_t)!!(RD8(0x1397fu + side) & 0x40u) != value) {
        if (value) CALL(MONITOR_ON, 0, side, 0);
        else CALL(MONITOR_OFF, side, 0, 0);
    }
    return (uint32_t)!!(RD8(0x1397fu + side) & 0x40u) == value ? RADIO_SET_APPLIED : RADIO_SET_REFUSED;
}

static uint8_t set_scan(unsigned side, uint32_t value)
{
    if (value > 1u) return RADIO_SET_REFUSED;
    if (!value) {
        if (scanning()) CALL(SCAN_STOP, side, 0, 0);
        return scanning() ? RADIO_SET_REFUSED : RADIO_SET_APPLIED;
    }
    if (scanning()) return RADIO_SET_APPLIED;
    if (CALL(SCAN_START, side, 0, 0) || !scanning()) return RADIO_SET_REFUSED;
    return RADIO_SET_APPLIED;
}

/* Stopping a scan must not wait for the checks a scan may itself trip: only
 * TX, the Home screen and no pop-up or entry screen over it. */
static int scan_stop_busy(void)
{
    return (RD8(0x12422u) & 0x80u) || RD8(0x11fddu) || (RD8(0xce9u) != 3u && RD8(0xce9u) != 4u) ||
           RD8(0xb44u) || RD8(0x13ed6u);
}

uint8_t radio_set(unsigned what, unsigned side, uint32_t value)
{
    if (side > 1u) return RADIO_SET_REFUSED;
    if (RD8(0x1c3c8u) == 1u && RD8(0x1c3c9u) && RD8(0x1c3cau) == side) return RADIO_SET_REFUSED; /* APRS has it */
    if (what == RADIO_SET_SCAN && !value) return scan_stop_busy() ? RADIO_SET_BUSY : set_scan(side, value);
    if (stock_busy(side)) return RADIO_SET_BUSY;
    if (what == RADIO_SET_SCAN) return set_scan(side, value);
    if (what == RADIO_SET_MONITOR) return set_monitor(side, value);
    if (what == RADIO_SET_POWER) {
        if (value > 2u) return RADIO_SET_REFUSED;
        CALL(TX_POWER, value, side, 0);
        CALL(REDRAW, 0, 0, 0);
        return RADIO_SET_APPLIED;
    }
    if (what == RADIO_SET_DUPLEX || what == RADIO_SET_TONE || what == RADIO_SET_SKIP) {
        if (scanning()) return RADIO_SET_BUSY;
        return what == RADIO_SET_SKIP ? set_skip(side, value) : set_record(what, side, value);
    }
    if (what == RADIO_SET_HZ) return set_hz(side, value);
    if (what == RADIO_SET_MEMORY) return set_memory(side, value);
    if (what == RADIO_SET_BANK) return set_bank(side, value);
    if (what != RADIO_SET_MODE || value > RADIO_MODE_MEMORY) return RADIO_SET_REFUSED;
    if (CALL(MODE_OF, side, 0, 0) != value + 1u) CALL(SWITCH_MODE, value, side, 0);
    return CALL(MODE_OF, side, 0, 0) == value + 1u ? RADIO_SET_APPLIED : RADIO_SET_REFUSED;
}

#define COMP(f) (LINK_COMP_ADDR + (uint32_t)offsetof(struct link_companion, f))
static uint32_t rd32(uint32_t a)
{
    return (uint32_t)RD8(a) << 24 | (uint32_t)RD8(a + 1u) << 16 | (uint32_t)RD8(a + 2u) << 8 | RD8(a + 3u);
}
/* The stored record: 49 bytes per memory from EEPROM address 0. Bytes 0-2 hold
 * the step kind (top 3 bits) and an 18-bit step count, 11-26 the name. Stock's
 * own unpacker (FFF283E3) also starts a stock follow-up action, so not that. */
#define RECORD 49u
#define RECORD_USED 27u
static struct { uint16_t next; uint8_t on; } list;
typedef char list_fits[LINK_LIST_ADDR + RADIO_LIST_HEAD + RADIO_LIST_ENTRY <= LINK_MSG_BOX_ADDR ? 1 : -1];
static void put16(uint32_t a, uint32_t v) { WR8(a, (uint8_t)(v >> 8)); WR8(a + 1u, (uint8_t)v); }
static void list_entry(uint32_t p, unsigned n)
{
    uint8_t rec[RECORD_USED];
    uint32_t hz;
    unsigned i;
    EEPROM_READ(n * RECORD, rec, RECORD_USED);
    hz = (uint32_t)(rec[0] & 3u) << 16 | (uint32_t)rec[1] << 8 | rec[2];
    switch (rec[0] >> 5) {
    case 0: hz *= 5000u; break;
    case 1: hz *= 6250u; break;
    case 2: hz = hz * 25000u / 3u; break;   /* 8.33 kHz: at most 137 MHz, fits */
    default: hz = 0; break;
    }
    put16(p, n);
    WR8(p + 2u, RD8(BANK_TABLE + 2u * n) & 0x1fu);
    WR8(p + 3u, RD8(BANK_TABLE + 2u * n + 1u));
    put16(p + 4u, hz >> 16);
    put16(p + 6u, hz);
    for (i = 0; i < 16u; ++i) WR8(p + 8u + i, rec[11u + i]);
}
/* One stored record per pass at most: ~1.1 ms on the EEPROM bus, short enough
 * that the module's receive poll (one byte per pass) keeps up. */
static void list_step(void)
{
    unsigned n = list.next;
    uint8_t len = RADIO_LIST_HEAD;
    if (!list.on || RD8(COMP(list_len))) return;             /* the last body is still waiting */
    if (!rd32(COMP(grant_left))) { list.on = 0; return; }
    if ((RD8(0x12422u) & 0x80u) || RD8(0x11fddu)) return;    /* not while transmitting */
    put16(LINK_LIST_ADDR, n);
    while (n < MEMORIES && (RD8(EMPTY_MAP + n / 8u) >> (n & 7u) & 1u)) ++n;
    if (n < MEMORIES) {
        list_entry(LINK_LIST_ADDR + RADIO_LIST_HEAD, n++);
        len += RADIO_LIST_ENTRY;
    }
    list.on = n < MEMORIES;
    list.next = (uint16_t)n;
    put16(LINK_LIST_ADDR + 2u, list.on ? n : RADIO_LIST_END);
    WR8(COMP(list_len), len);
}
static uint8_t list_start(uint32_t from)
{
    if (from >= MEMORIES) return RADIO_SET_REFUSED;
    list.next = (uint16_t)from;
    list.on = 1;
    return RADIO_SET_APPLIED;
}

void radio_set_tick(void)
{
    uint8_t result = RADIO_SET_UNAUTHORIZED;
    uint8_t what = RD8(COMP(set_what));
    if (!rd32(0x1c00cu) || rd32(LINK_COMP_ADDR) != LINK_COMP_MAGIC) { list.on = 0; return; }
    if (RD8(COMP(set_state)) != LINK_SET_REQUESTED) { list_step(); return; }
    if (rd32(COMP(grant_left)))          /* the module checked; check again where it matters */
        result = what == RADIO_SET_LIST ? list_start(rd32(COMP(set_value))) :
                 radio_set(what, RD8(COMP(set_side)), rd32(COMP(set_value)));
    WR8(COMP(set_result), result);
    WR8(COMP(set_state), LINK_SET_DONE);
}
