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
uint32_t radio_test_call4(uint32_t fn, uint32_t a, uint32_t b, uint32_t c, uint32_t d);
#define CALL4 radio_test_call4
uint8_t radio_test_rom(uint32_t a);
#define ROM8(a) radio_test_rom(a)
#else
static __attribute__((noipa)) uint8_t rd(uint32_t a) { return *(volatile uint8_t *)a; }
#define RD8(a) rd(a)
#define WR8(a, v) (*(volatile uint8_t *)(a) = (v))
#define ROM8(a) rd(a)
#define EEPROM_READ ((uint32_t (*)(uint32_t, uint8_t *, uint32_t))0xfff1f08cu)
#define CALL(fn, a, b, c) (((uint32_t (*)(uint32_t, uint32_t, uint32_t))(fn))(a, b, c))
#define CALL4(fn, a, b, c, d) (((uint32_t (*)(uint32_t, uint32_t, uint32_t, uint32_t))(fn))(a, b, c, d))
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
#define SCAN_START    0xfff502f2u /* (side): the kind last chosen; FFF50328 only opens the list */
#define SCAN_STOP     0xfff4f1b2u /* (side) */
#define MONITOR_ON    0xfff39f24u /* (0, side) */
#define MONITOR_OFF   0xfff3a0c7u /* (side) */
#define VOLUME_STEP   0xfff3dff0u /* (0 down | 1 up, side): stock's mic key */
#define VOLUME_LEVEL  0xfff25a7au /* (step 0-32): the raw level */
#define SQUELCH_STEP  0xfff3e936u /* (0 down | 1 up, side) */
#define OPER_SET      0xfff3c85du /* (mode, side) */
#define OPER_NOT       0xfff3c91cu /* (mode, hz): 0 = allowed there */
#define STEP_NOT      0xfff28f8bu /* (step index, hz): 0 = allowed there */
#define STEP_CHANGED  0xfff60f17u /* (side, 0): the step in use follows the setting */
#define VOLUME        0x13d79u    /* raw level per side */
#define SQUELCH       0x13d7bu    /* raw level per side */
#define SQUELCH_TABLE 0xfffc9c91u /* 33 raw levels */
#define SETTINGS      0xfffa5968u /* 40 B per menu setting: +0 address, +4 bytes */
#define SETTING_BUFFER 0x9f4u     /* the address when stock computes the value instead */
#define SETTING_PER_SIDE 0xfff2d42du /* the +24 routine of settings kept per side */
#define MAIN_SIDE     0xfff0f199u
#define WORK          0x122a1u    /* working record, 57 bytes per side */
#define SKIP_MAP      0x103e2u    /* bit set: memory skipped */
#define PSKIP_MAP     0x1045fu
#define MEMORIES      1000u
#define BANKS         26u
#define EMPTY_MAP     0x10364u    /* bit set: memory not programmed */
#define BANK_TABLE    0x104dcu    /* per memory: flags << 5 | bank, channel in it */
/* Stock's own memory editor (FFF57248) loads a memory here, changes it here and stores it from here. */
#define EDIT_BUFFER   0x10cacu    /* a working record; +90 skip, +91 bank, +92 channel in it */
#define EDIT_LOAD     0xfff27d37u /* (memory, side): an empty one gives a blank record */
#define EDIT_STORE    0xfff274dfu /* (0 store | 1 clear, 1 from EDIT_BUFFER, memory, side); reloads that side */
#define BAND_DEFAULTS 0xfff28682u /* (record, band) */
#define FM_DEFAULTS   0xfff5510eu /* (record): call signs, digital squelch off */
#define BAND_STEP     0xfff28812u /* (band): tuning step */

static uint32_t rd32(uint32_t a)
{
    return (uint32_t)RD8(a) << 24 | (uint32_t)RD8(a + 1u) << 16 | (uint32_t)RD8(a + 2u) << 8 | RD8(a + 3u);
}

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

static unsigned scanning(unsigned side) { return RD8(0x1397du + side) >> 7; }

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

/* Tone frequency or DTCS code, whether or not that tone type is on now. */
static uint8_t set_tone_value(unsigned side, uint32_t value)
{
    uint32_t rec = WORK + 57u * side, mode = CALL(MODE_OF, side, 0, 0), index = value & 0xffu;
    if ((mode != 1u && mode != 2u && mode != 4u) || CALL(OPER_MODE, side, 0, 0) > 1u) return RADIO_SET_REFUSED;
    if (value >> 8 == RADIO_TONE_TONE && index < 50u) {
        WR8(rec + 13u, (uint8_t)((RD8(rec + 13u) & 3u) | index << 2));
    } else if (value >> 8 == RADIO_TONE_TSQL && index < 50u) {
        WR8(rec + 13u, (uint8_t)((RD8(rec + 13u) & 0xfcu) | index >> 4));
        WR8(rec + 14u, (uint8_t)((RD8(rec + 14u) & 0x0fu) | index << 4));
    } else if (value >> 8 == RADIO_TONE_DTCS && index < 104u) {
        WR8(rec + 15u, (uint8_t)index);
    } else return RADIO_SET_REFUSED;
    CALL(VFO_SAVE, side, 0, 0);
    CALL(TONE_CHANGED, side, 0, 0);
    CALL(REDRAW, 0, 0, 0);
    return RADIO_SET_APPLIED;
}

/* Stock only steps, and everything that applies a level hangs off that step. So
 * go one short of the wanted level and let stock take the last step. */
static uint32_t raw_level(unsigned what, uint32_t step)
{
    return what == RADIO_SET_VOLUME ? CALL(VOLUME_LEVEL, step, 0, 0) & 0xffu : ROM8(SQUELCH_TABLE + step);
}
static uint8_t set_level(unsigned what, unsigned side, uint32_t value)
{
    uint32_t at = (what == RADIO_SET_VOLUME ? VOLUME : SQUELCH) + side;
    if (value > RADIO_LEVEL_MAX) return RADIO_SET_REFUSED;
    if (RD8(at) != raw_level(what, value)) {
        WR8(at, (uint8_t)raw_level(what, value ? value - 1u : 1u));
        CALL(what == RADIO_SET_VOLUME ? VOLUME_STEP : SQUELCH_STEP, !!value, side, 0);
    }
    return RD8(at) == raw_level(what, value) ? RADIO_SET_APPLIED : RADIO_SET_REFUSED;
}

static uint8_t set_oper(unsigned side, uint32_t value)
{
    uint32_t mode = CALL(MODE_OF, side, 0, 0), hz = rd32(WORK + 57u * side);
    if (value > RADIO_OPER_AMN || value == 2u || (mode != 1u && mode != 2u)) return RADIO_SET_REFUSED;
    if (CALL(OPER_MODE, side, 0, 0) == value) return RADIO_SET_APPLIED;
    if (CALL(OPER_NOT, value, hz, 0)) return RADIO_SET_REFUSED;
    CALL(OPER_SET, value, side, 0);
    return CALL(OPER_MODE, side, 0, 0) == value ? RADIO_SET_APPLIED : RADIO_SET_REFUSED;
}

/* As stock's own step pop-up (FFF486C6); no scan runs here, stock_busy saw to that. */
static uint8_t set_step(unsigned side, uint32_t value)
{
    uint32_t rec = WORK + 57u * side;
    if (value > 0xffu || CALL(MODE_OF, side, 0, 0) != 1u || CALL(STEP_NOT, value, rd32(rec), 0)) return RADIO_SET_REFUSED;
    if (RD8(rec + 10u) != value) {
        WR8(rec + 10u, (uint8_t)value);
        if (!(RD8(0xa92u) & 8u)) CALL(STEP_CHANGED, side, 0, 0);
        CALL(VFO_SAVE, side, 0, 0);
        CALL(REDRAW, 0, 0, 0);
    }
    return RADIO_SET_APPLIED;
}

static uint32_t rom32(uint32_t a)
{
    return (uint32_t)ROM8(a) << 24 | (uint32_t)ROM8(a + 1u) << 16 | (uint32_t)ROM8(a + 2u) << 8 | ROM8(a + 3u);
}
/* The menu shows and changes the MAIN side's copy of a per-side setting. */
static uint32_t setting_at(unsigned id)
{
    uint32_t d = SETTINGS + 40u * id, at = rom32(d);
    return rom32(d + 24u) == SETTING_PER_SIDE ? at + (CALL(MAIN_SIDE, 0, 0, 0) & 1u) : at;
}
int radio_setting_editable(unsigned id)
{
    static const uint8_t ok[] = {0xc0, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x38, 0xef, 0x80, 0x02, 0x00, 0x00, 0xe0, 0x70, 0xfe, 0xff, 0xe7, 0x2b};
    return id / 8u < sizeof ok && (ok[id / 8u] >> (id & 7u) & 1u);
}
/* As the menu's own commit (FFF2CBC4, FFF2C5CD): the byte, then the setting's +28
 * routine. Stock's background autosave (FFF1BB26) sees the change and stores it. */
static uint8_t set_setting(uint32_t value)
{
    uint32_t id = value >> 8, d = SETTINGS + 40u * id, at;
    value &= 0xffu;
    if (!radio_setting_editable(id) || ROM8(d + 4u) != 1u || value < ROM8(d + 12u) || value > ROM8(d + 16u)) return RADIO_SET_REFUSED;
    at = setting_at(id);
    if (at < 0x138a2u || at > 0x1395fu) return RADIO_SET_REFUSED;  /* the menu's own block */
    if (RD8(at) != value) {
        WR8(at, (uint8_t)value);
        CALL(rom32(d + 28u), id, 0, 0);
        CALL(REDRAW, 0, 0, 0);
    }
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
    if (scanning(side) != value) CALL(value ? SCAN_START : SCAN_STOP, side, 0, 0);
    return scanning(side) == value ? RADIO_SET_APPLIED : RADIO_SET_REFUSED;
}

/* Stopping a scan must not wait for the checks a scan may itself trip: only
 * TX, the Home screen and no pop-up or entry screen over it. */
static int scan_stop_busy(void)
{
    return (RD8(0x12422u) & 0x80u) || RD8(0x11fddu) || (RD8(0xce9u) != 3u && RD8(0xce9u) != 4u) ||
           RD8(0xb44u) || RD8(0x13ed6u);
}

static uint8_t edit_step(unsigned step, uint32_t value);
uint8_t radio_set(unsigned what, unsigned side, uint32_t value)
{
    if (what == RADIO_SET_EDIT) return edit_step(side, value);
    if (side > 1u) return RADIO_SET_REFUSED;
    if (what == RADIO_SET_SETTING) return stock_busy(side) ? RADIO_SET_BUSY : set_setting(value); /* the whole radio's */
    /* APRS owns that side's frequency, mode and tone; its power and levels are still the user's. */
    if (RD8(0x1c3c8u) == 1u && RD8(0x1c3c9u) && RD8(0x1c3cau) == side &&
        what != RADIO_SET_POWER && what != RADIO_SET_VOLUME && what != RADIO_SET_SQUELCH) return RADIO_SET_REFUSED;
    if (what == RADIO_SET_SCAN && (!value || scanning(side)))
        return scan_stop_busy() ? RADIO_SET_BUSY : set_scan(side, value);
    if (stock_busy(side)) return RADIO_SET_BUSY;
    if (what == RADIO_SET_SCAN) return set_scan(side, value);
    if (what == RADIO_SET_MONITOR) return set_monitor(side, value);
    if (what == RADIO_SET_POWER) {
        if (value > 2u) return RADIO_SET_REFUSED;
        CALL(TX_POWER, value, side, 0);
        CALL(REDRAW, 0, 0, 0);
        return RADIO_SET_APPLIED;
    }
    if (what == RADIO_SET_SKIP) return set_skip(side, value);
    if (what == RADIO_SET_DUPLEX || what == RADIO_SET_TONE) return set_record(what, side, value);
    if (what == RADIO_SET_VOLUME || what == RADIO_SET_SQUELCH) return set_level(what, side, value);
    if (what == RADIO_SET_OPER) return set_oper(side, value);
    if (what == RADIO_SET_STEP) return set_step(side, value);
    if (what == RADIO_SET_TONE_VALUE) return set_tone_value(side, value);
    if (what == RADIO_SET_HZ) return set_hz(side, value);
    if (what == RADIO_SET_MEMORY) return set_memory(side, value);
    if (what == RADIO_SET_BANK) return set_bank(side, value);
    if (what != RADIO_SET_MODE || value > RADIO_MODE_MEMORY) return RADIO_SET_REFUSED;
    if (CALL(MODE_OF, side, 0, 0) != value + 1u) CALL(SWITCH_MODE, value, side, 0);
    return CALL(MODE_OF, side, 0, 0) == value + 1u ? RADIO_SET_APPLIED : RADIO_SET_REFUSED;
}

#define COMP(f) (LINK_COMP_ADDR + (uint32_t)offsetof(struct link_companion, f))
/* The stored record: 49 bytes per memory from EEPROM address 0. Bytes 0-2 hold
 * the step kind (top 3 bits) and an 18-bit step count, 11-26 the name. Stock's
 * own unpacker (FFF283E3) also starts a stock follow-up action, so not that. */
#define RECORD 49u
#define RECORD_USED 27u
static struct { uint16_t next; uint8_t on, settings; } list;
typedef char settings_fit[RADIO_SETTINGS_PAGE * 2 <= RADIO_LIST_ENTRY ? 1 : -1];
typedef char list_fits[LINK_LIST_ADDR + RADIO_LIST_HEAD + RADIO_LIST_ENTRY <= LINK_MSG_BOX_ADDR ? 1 : -1];
static void put16(uint32_t a, uint32_t v) { WR8(a, (uint8_t)(v >> 8)); WR8(a + 1u, (uint8_t)v); }
static uint32_t steps_hz(uint32_t steps, unsigned kind)
{
    return kind == 0u ? steps * 5000u : kind == 1u ? steps * 6250u :
           kind == 2u ? steps * 25000u / 3u : 0u;   /* 8.33 kHz: at most 137 MHz, fits */
}
static void list_entry(uint32_t p, unsigned n)
{
    uint8_t rec[RECORD_USED];
    uint32_t hz;
    unsigned i;
    EEPROM_READ(n * RECORD, rec, RECORD_USED);
    hz = steps_hz((uint32_t)(rec[0] & 3u) << 16 | (uint32_t)rec[1] << 8 | rec[2], rec[0] >> 5);
    put16(p, n);
    WR8(p + 2u, RD8(BANK_TABLE + 2u * n) & 0x1fu);
    WR8(p + 3u, RD8(BANK_TABLE + 2u * n + 1u));
    put16(p + 4u, hz >> 16);
    put16(p + 6u, hz);
    for (i = 0; i < 16u; ++i) WR8(p + 8u + i, rec[11u + i]);
}
static uint32_t setting(unsigned id)
{
    uint32_t at = setting_at(id);
    unsigned size = ROM8(SETTINGS + 40u * id + 4u);
    if (at == SETTING_BUFFER || at < 0x800u || at >= 0x14000u || size - 1u > 1u) return 0;
    return size == 1u ? RD8(at) : (uint32_t)RD8(at) << 8 | RD8(at + 1u);
}
static void settings_step(void)
{
    unsigned n = list.next, i;
    put16(LINK_LIST_ADDR, n);
    for (i = 0; i < RADIO_SETTINGS_PAGE && n < RADIO_SETTINGS; ++i, ++n)
        put16(LINK_LIST_ADDR + RADIO_LIST_HEAD + 2u * i, setting(n));
    list.on = n < RADIO_SETTINGS;
    list.next = (uint16_t)n;
    put16(LINK_LIST_ADDR + 2u, list.on ? n : RADIO_LIST_END);
    WR8(COMP(list_type), LINK_LIST_SETTINGS);
    WR8(COMP(list_len), (uint8_t)(RADIO_LIST_HEAD + 2u * i));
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
    if (list.settings) { settings_step(); return; }
    put16(LINK_LIST_ADDR, n);
    while (n < MEMORIES && (RD8(EMPTY_MAP + n / 8u) >> (n & 7u) & 1u)) ++n;
    if (n < MEMORIES) {
        list_entry(LINK_LIST_ADDR + RADIO_LIST_HEAD, n++);
        len += RADIO_LIST_ENTRY;
    }
    list.on = n < MEMORIES;
    list.next = (uint16_t)n;
    put16(LINK_LIST_ADDR + 2u, list.on ? n : RADIO_LIST_END);
    WR8(COMP(list_type), LINK_LIST_MEMORIES);
    WR8(COMP(list_len), len);
}
static uint8_t list_start(uint32_t from, uint8_t settings)
{
    if (from >= (settings ? RADIO_SETTINGS : MEMORIES)) return RADIO_SET_REFUSED;
    list.settings = settings;
    list.next = (uint16_t)from;
    list.on = 1;
    return RADIO_SET_APPLIED;
}

static unsigned empty(unsigned n) { return RD8(EMPTY_MAP + n / 8u) >> (n & 7u) & 1u; }
static void record_body(uint8_t *b, unsigned n)
{
    unsigned i, bit = n & 7u;
    for (i = 0; i < RADIO_RECORD_LEN; ++i) b[i] = 0;
    b[0] = (uint8_t)(n >> 8);
    b[1] = (uint8_t)n;
    b[2] = RD8(BANK_TABLE + 2u * n) & 0x1fu;
    b[3] = RD8(BANK_TABLE + 2u * n + 1u);
    if (empty(n)) { b[4] = RADIO_RECORD_EMPTY; return; }
    b[4] = (uint8_t)((RD8(PSKIP_MAP + n / 8u) >> bit & 1u) ? RADIO_RECORD_PSKIP :
                     (RD8(SKIP_MAP + n / 8u) >> bit & 1u) ? RADIO_RECORD_SKIP : 0u);
    EEPROM_READ(n * RECORD, b + RADIO_RECORD_RAW, RECORD_USED);
}
static uint8_t record_send(uint32_t n)
{
    uint8_t b[RADIO_RECORD_LEN];
    unsigned i;
    if (n >= MEMORIES) return RADIO_SET_REFUSED;
    if (list.on || RD8(COMP(list_len))) return RADIO_SET_BUSY;
    record_body(b, n);
    for (i = 0; i < RADIO_RECORD_LEN; ++i) WR8(LINK_LIST_ADDR + i, b[i]);
    WR8(COMP(list_type), LINK_LIST_RECORD);
    WR8(COMP(list_len), RADIO_RECORD_LEN);
    return RADIO_SET_APPLIED;
}

#define EDIT_ALL (4u + 4u * RADIO_EDIT_STEPS)
struct radio_edit { uint32_t on; uint8_t all[EDIT_ALL]; uint16_t seen, got; };   /* all: the number, then steps 1-8 */
#define EDIT_ON 0x45444954u    /* "EDIT": this RAM is not cleared at boot */
/* Between the receiver's control block and its ring (OVERVIEW RAM map): the resident's own 4 KB is full. */
#define EDIT_STATE 0x1b780u
typedef char edit_fits[EDIT_STATE + sizeof(struct radio_edit) <= 0x1b7c0u ? 1 : -1];
#ifdef RADIO_SET_HOST_TEST
static struct radio_edit edit;
#else
#define edit (*(struct radio_edit *)EDIT_STATE)
#endif
typedef char record_fits[RADIO_RECORD_RAW + RECORD_USED == RADIO_RECORD_LEN ? 1 : -1];
static uint32_t edit32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void edit_put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
#define STEP(s) edit32(edit.all + 4u * (s))

/* The record keeps a count of steps: refuse what it would round. */
static int step_kind(uint32_t hz)
{
    unsigned kind = CALL(STEP_CLASS, hz, CALL(BAND_OF, hz, 0, 0), 0);
    if (kind > 2u) return -1;
    if (kind == 2u ? steps_hz((hz * 3u + 12500u) / 25000u, 2u) != hz : hz % (kind ? 6250u : 5000u)) return -1;
    return (int)kind;
}
static void edit_nibbles(uint32_t at, unsigned keep, unsigned v) { WR8(at, (uint8_t)((RD8(at) & keep) | v)); }

static uint8_t edit_store(unsigned n, unsigned side)
{
    const uint32_t rec = EDIT_BUFFER, hz = STEP(RADIO_EDIT_HZ), offset = STEP(RADIO_EDIT_OFFSET),
                   f = STEP(RADIO_EDIT_FIELDS), place = STEP(RADIO_EDIT_PLACE);
    const unsigned mode = f >> 28, duplex = f >> 26 & 3u, tone = f >> 22 & 15u, ctcss = f >> 16 & 63u,
                   tsql = f >> 8 & 63u, dtcs = f & 127u, skip = place >> 16, bank = place >> 8 & 0xffu, channel = place & 0xffu;
    const unsigned blank = empty(n);
    const uint8_t *name = edit.all + 4u * RADIO_EDIT_NAME;
    uint8_t now[RADIO_RECORD_LEN];
    unsigned i;
    int kind, shift;
    if (hz > 999999999u || CALL(OUT_OF_RANGE, hz, 0, 0) || (kind = step_kind(hz)) < 0) return RADIO_SET_REFUSED;
    if (offset > 99999999u || offset % 5000u) {           /* the offset has 16 bits of its own step count */
        if (offset > 99999999u || offset % 6250u) return RADIO_SET_REFUSED;
        shift = 1;
    } else shift = 0;
    if (duplex > 2u || tone > 11u || tone == 2u || tone == 4u || ctcss >= 50u || tsql >= 50u || dtcs >= 104u || skip > 2u) return RADIO_SET_REFUSED;
    if (!(bank < BANKS && channel < 100u) && !(bank == 0xffu && channel == 0xffu)) return RADIO_SET_REFUSED;
    for (i = 0; i < 16u; ++i)
        if (name[i] < 0x20u || name[i] > 0x7eu) return RADIO_SET_REFUSED;
    for (i = 0; bank != 0xffu && i < MEMORIES; ++i)       /* one memory per place in a bank */
        if (i != n && !empty(i) && (RD8(BANK_TABLE + 2u * i) & 0x1fu) == bank && RD8(BANK_TABLE + 2u * i + 1u) == channel) return RADIO_SET_REFUSED;

    CALL(EDIT_LOAD, n, side, 0);
    /* DV may stay in a memory that has it, never be put into one: with GPS Auto TX it can transmit by itself. */
    if (mode == 5u ? blank || RD8(rec + 9u) != 5u : mode > 4u || mode == 2u || CALL(OPER_NOT, mode, hz, 0)) return RADIO_SET_REFUSED;
    if (blank) {
        put16(rec, hz >> 16); put16(rec + 2u, hz);
        CALL(BAND_DEFAULTS, rec, CALL(BAND_OF, hz, 0, 0), 0);
        WR8(rec + 9u, (uint8_t)mode);
        CALL(FM_DEFAULTS, rec, 0, 0);
    } else if (CALL(BAND_OF, rd32(rec), 0, 0) != CALL(BAND_OF, hz, 0, 0)) {
        WR8(rec + 10u, (uint8_t)CALL(BAND_STEP, CALL(BAND_OF, hz, 0, 0), 0, 0));
    }
    put16(rec, hz >> 16); put16(rec + 2u, hz);
    put16(rec + 4u, offset >> 16); put16(rec + 6u, offset);
    WR8(rec + 8u, (uint8_t)(shift << 4 | kind));
    WR8(rec + 9u, (uint8_t)mode);
    edit_nibbles(rec + 12u, 0xf3u, duplex << 2);
    WR8(rec + 13u, (uint8_t)(ctcss << 2 | tsql >> 4));
    WR8(rec + 14u, (uint8_t)(tsql << 4 | tone));
    WR8(rec + 15u, (uint8_t)dtcs);
    for (i = 0; i < 16u; ++i) WR8(rec + 41u + i, name[i]);
    WR8(rec + 90u, (uint8_t)skip);
    WR8(rec + 91u, (uint8_t)bank);
    WR8(rec + 92u, (uint8_t)channel);
    CALL4(EDIT_STORE, 0, 1, n, side);

    /* What the radio really holds now, field by field. Written by now, so never REFUSED from here on.
     * Bits nobody asked about (the step, call signs, spare bits) are not judged. */
    record_body(now, n);
    if (now[4] != (skip == 2u ? RADIO_RECORD_PSKIP : skip ? RADIO_RECORD_SKIP : 0) || now[2] != (bank & 0x1fu) || now[3] != channel ||
        steps_hz((uint32_t)(now[5] & 3u) << 16 | (uint32_t)now[6] << 8 | now[7], now[5] >> 5) != hz ||
        steps_hz((uint32_t)now[8] << 8 | now[9], now[5] >> 2 & 7u) != offset ||
        now[10] != (ctcss << 2 | tsql >> 4) || now[11] != ((tsql & 15u) << 4 | mode) || (now[12] & 127u) != dtcs ||
        now[15] >> 2 != (tone << 2 | duplex)) return RADIO_SET_UNVERIFIED;
    for (i = 0; i < 16u; ++i) if (now[16u + i] != name[i]) return RADIO_SET_UNVERIFIED;
    return RADIO_SET_APPLIED;
}

static uint8_t edit_step(unsigned step, uint32_t value)
{
    uint8_t body[RADIO_RECORD_LEN];
    unsigned n, side, other, aprs;
    if (step == RADIO_EDIT_BEGIN) {
        edit.on = value >> 16 < MEMORIES ? EDIT_ON : 0;
        edit_put32(edit.all, value >> 16);
        edit.seen = (uint16_t)value;
        edit.got = 0;
        return edit.on ? RADIO_SET_APPLIED : RADIO_SET_REFUSED;
    }
    if (edit.on != EDIT_ON || step > RADIO_EDIT_CLEAR) return RADIO_SET_REFUSED;
    if (step <= RADIO_EDIT_STEPS) {
        edit_put32(edit.all + 4u * step, value);
        edit.got |= (uint16_t)(1u << step);
        return RADIO_SET_APPLIED;
    }
    n = edit32(edit.all);
    side = CALL(MAIN_SIDE, 0, 0, 0) & 1u;
    aprs = RD8(0x1c3c8u) == 1u && RD8(0x1c3c9u) ? RD8(0x1c3cau) : 2u;
    if (side == aprs) side ^= 1u;                         /* stock reloads this side; APRS keeps its own */
    other = side ^ 1u;
    if (stock_busy(side) || stock_busy(other)) return RADIO_SET_BUSY;   /* the steps are kept: ask again */
    edit.on = 0;                                          /* one try */
    record_body(body, n);
    if (radio_crc(body, sizeof body) != edit.seen) return RADIO_SET_REFUSED;   /* changed since it was shown */
    if (step == RADIO_EDIT_STORE) {
        uint8_t result;
        if (edit.got != 0x1feu || value != radio_crc(edit.all, EDIT_ALL)) return RADIO_SET_REFUSED;
        result = edit_store(n, side);
        if (result != RADIO_SET_REFUSED && other != aprs && CALL(MODE_OF, other, 0, 0) == 2u && (CALL(MEMORY_NUMBER, other, 0, 0) & 0xffffu) == n)
            CALL(LOAD_MEMORY, other, 0, 0);
        CALL(REDRAW, 0, 0, 0);
        return result;
    }
    if (value != radio_crc(edit.all, 4) || empty(n)) return RADIO_SET_REFUSED;
    for (side = 0; side < 2u; ++side)                     /* not from under a side that shows it, or APRS came from it */
        if ((CALL(MEMORY_NUMBER, side, 0, 0) & 0xffffu) == n) return RADIO_SET_REFUSED;
    CALL4(EDIT_STORE, 1, 1, n, other ^ 1u);
    CALL(REDRAW, 0, 0, 0);
    return empty(n) ? RADIO_SET_APPLIED : RADIO_SET_UNVERIFIED;
}

void radio_set_tick(void)
{
    uint8_t result = RADIO_SET_UNAUTHORIZED;
    uint8_t what = RD8(COMP(set_what));
    if (!rd32(0x1c00cu) || rd32(LINK_COMP_ADDR) != LINK_COMP_MAGIC) { list.on = 0; return; }
    if (RD8(COMP(set_state)) != LINK_SET_REQUESTED) { list_step(); return; }
    if (rd32(COMP(grant_left)))          /* the module checked; check again where it matters */
        result = what == RADIO_SET_LIST || what == RADIO_SET_SETTINGS ?
                 list_start(rd32(COMP(set_value)), what == RADIO_SET_SETTINGS) :
                 what == RADIO_SET_RECORD ? record_send(rd32(COMP(set_value))) :
                 radio_set(what, RD8(COMP(set_side)), rd32(COMP(set_value)));
    WR8(COMP(set_result), result);
    WR8(COMP(set_state), LINK_SET_DONE);
}
