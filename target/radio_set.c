#include <stddef.h>
#include "link_companion.h"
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

uint8_t radio_set(unsigned what, unsigned side, uint32_t value)
{
    if (side > 1u) return RADIO_SET_REFUSED;
    if (RD8(0x1c3c8u) == 1u && RD8(0x1c3c9u) && RD8(0x1c3cau) == side) return RADIO_SET_REFUSED; /* APRS has it */
    if (stock_busy(side)) return RADIO_SET_BUSY;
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
static void wr32(uint32_t a, uint32_t v)
{
    WR8(a, (uint8_t)(v >> 24)); WR8(a + 1u, (uint8_t)(v >> 16)); WR8(a + 2u, (uint8_t)(v >> 8)); WR8(a + 3u, (uint8_t)v);
}

/* The stored record: 49 bytes per memory from EEPROM address 0. Bytes 0-2 hold
 * the step kind (top 3 bits) and an 18-bit step count, 11-26 the name. Stock's
 * own unpacker (FFF283E3) also starts a stock follow-up action, so not that. */
#define RECORD 49u
#define RECORD_USED 27u
static struct { uint16_t next; uint8_t on, fill, body[RADIO_LIST_HEAD + RADIO_LIST_MAX * RADIO_LIST_ENTRY]; } list;
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void list_entry(uint8_t *p, unsigned n)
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
    p[2] = RD8(BANK_TABLE + 2u * n) & 0x1fu;
    p[3] = RD8(BANK_TABLE + 2u * n + 1u);
    put16(p + 4, hz >> 16);
    put16(p + 6, hz);
    for (i = 0; i < 16u; ++i) p[8 + i] = rec[11u + i];
}
/* One stored record per pass at most: ~1.1 ms on the EEPROM bus, short enough
 * that the module's receive poll (one byte per pass) keeps up. */
static void list_step(void)
{
    if (!list.on || rd32(COMP(out))) return;                 /* the last body is still waiting */
    if (!rd32(COMP(grant_left))) { list.on = 0; return; }
    if ((RD8(0x12422u) & 0x80u) || RD8(0x11fddu)) return;    /* not while transmitting */
    if (!list.fill) put16(list.body, list.next);
    while (list.next < MEMORIES && list.fill < RADIO_LIST_MAX) {
        unsigned n = list.next++;
        if (RD8(EMPTY_MAP + n / 8u) >> (n & 7u) & 1u) continue;
        list_entry(list.body + RADIO_LIST_HEAD + RADIO_LIST_ENTRY * list.fill++, n);
        return;
    }
    list.on = list.next < MEMORIES;
    put16(list.body + 2, list.on ? list.next : RADIO_LIST_END);
    WR8(COMP(out_len), 0);
    WR8(COMP(out_len) + 1u, (uint8_t)(RADIO_LIST_HEAD + RADIO_LIST_ENTRY * list.fill));
    list.fill = 0;
    wr32(COMP(out), (uint32_t)(uintptr_t)list.body);
}
static uint8_t list_start(uint32_t from)
{
    if (from >= MEMORIES) return RADIO_SET_REFUSED;
    list.next = (uint16_t)from;
    list.fill = 0;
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
