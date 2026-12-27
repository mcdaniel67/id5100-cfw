/* radio_set.c against a small model of the stock routines it calls. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define RADIO_SET_HOST_TEST
#include "radio_set.c"

uint8_t radio_test_ram[0x20000];
static unsigned calls, writes;
static uint32_t mode[2] = {1, 2}, bank_mode[2] = {1, 1}, hz[2], memory[2], busy_fn;
static int saved;
static unsigned power_calls, skip_calls, scan_fails, fm_mode, toned;
#define SETTING_HOOK 0xfff34952u
static unsigned main_side, hooks, hook_id;
static uint8_t vol(uint32_t i) { return (uint8_t)(i * 7u + 1u); }
static uint8_t sql(uint32_t i) { return (uint8_t)(i * 6u); }
/* Setting 0 is computed, 1 one byte, 2 two bytes, 3 absent, 4 outside RAM; the rest one byte. */
uint8_t radio_test_rom(uint32_t a)
{
    static const uint32_t at[] = {0x9f4, 0x13a50, 0x13b86, 0, 0x20000};
    uint32_t id, off;
    if (a >= SQUELCH_TABLE && a < SQUELCH_TABLE + 33u) return sql(a - SQUELCH_TABLE);
    assert(a >= SETTINGS && a < SETTINGS + 256u * 40u);
    id = (a - SETTINGS) / 40u; off = (a - SETTINGS) % 40u;
    if (off == 4u) return id == 2u ? 2 : 1;
    if (off == 12u) return id == 121u;                    /* one with a lowest value */
    if (off == 16u) return id == 6u ? 10 : 1;
    if (off >= 24u && off < 32u) return (uint8_t)((off >= 28u ? SETTING_HOOK : id == 6u ? SETTING_PER_SIDE : 0u) >> (24u - 8u * (off & 3u)));
    assert(off < 4u);
    return (uint8_t)((id < 5u ? at[id] : 0x138a2u + id) >> (24u - 8u * off));
}
static unsigned steps, not_there = 9, step_fits, reload_other, step_class = 7;
uint32_t radio_test_call(uint32_t fn, uint32_t a, uint32_t b, uint32_t c)
{
    calls++;
    if (fn == busy_fn) return 1;
    if (fn == 0xfff4e6edu) return radio_test_ram[0x1397d + a] >> 7; /* stock: is this side scanning */
    switch (fn) {
    case MODE_OF: return mode[a];
    case MAIN_SIDE: return main_side;
    case SETTING_HOOK: hooks++; hook_id = a; return 0;
    case BANK_MODE: return bank_mode[a];
    case OUT_OF_RANGE: return a > 550000000u;
    case BAND_OF: return 2;
    case STEP_CLASS: assert(b == 2); return step_class;
    case SWITCH_MODE: writes++; mode[b] = a + 1; return 0;
    case VFO_ENTRY: writes++; assert(b == 7 && mode[c] == 1); hz[c] = a; return 0;
    case VFO_CHANGED: /* STEP_CHANGED is the same routine */ if (!b) step_fits++; else assert(b == 1); return 0;
    case VFO_SAVE: saved++; return 0;
    case TX_POWER: writes++; assert(a <= 2 && b < 2); power_calls++; return 0;
    case OPER_MODE: return fm_mode;
    case VOLUME_LEVEL: assert(a <= 32); return vol(a);
    case VOLUME_STEP: case SQUELCH_STEP: {
        uint8_t *at = radio_test_ram + (fn == VOLUME_STEP ? VOLUME : SQUELCH) + b, i;
        writes++; steps++; assert(a <= 1 && b < 2);
        for (i = 0; (fn == VOLUME_STEP ? vol(i) : sql(i)) != *at; i++) assert(i < 32);
        i = (uint8_t)(a ? i + 1 : i - 1); assert(i <= 32);
        *at = fn == VOLUME_STEP ? vol(i) : sql(i); return 0;
    }
    case STEP_NOT: assert(b == 0x11223344u); return a > 14 || a == 3;
    case OPER_NOT: return a == not_there;
    case OPER_SET: writes++; assert(b < 2); fm_mode = a; return 0;
    case TONE_CHANGED: toned++; return 0;
    case MEMORY_NUMBER: return memory[a];
    case SKIP_SET: {
        writes++; skip_calls++; assert(a <= 2 && b < 1000 && !c);
        uint8_t bit = (uint8_t)(1u << (b & 7));
        radio_test_ram[SKIP_MAP + b / 8] &= (uint8_t)~bit; radio_test_ram[PSKIP_MAP + b / 8] &= (uint8_t)~bit;
        if (a == 1) radio_test_ram[SKIP_MAP + b / 8] |= bit;
        if (a == 2) radio_test_ram[PSKIP_MAP + b / 8] |= bit;
        return 0;
    }
    case SCAN_START: writes++; if (!scan_fails) radio_test_ram[0x1397d + a] |= 0x80; return 0;
    case SCAN_STOP: writes++; radio_test_ram[0x1397d + a] &= 0x7f; return 1;
    case MONITOR_ON: writes++; assert(!a && b < 2); radio_test_ram[0x1397f + b] |= 0x40; return 0;
    case MONITOR_OFF: writes++; radio_test_ram[0x1397f + a] &= (uint8_t)~0x40; return 0;
    case OPEN_BANK: writes++; radio_test_ram[0x12335 + b] = (uint8_t)a; return 0;
    case SET_BANK_LAST: assert(b == radio_test_ram[0x12335 + c]); radio_test_ram[0x1233f + 26 * c + b] = (uint8_t)a; return 0;
    case SET_MEMORY: writes++; assert(mode[b] == 2); memory[b] = a; return 0;
    case GO_MEMORY: writes++; mode[b] = 2; bank_mode[b] = 0; memory[b] = a; return 0;
    case EDIT_LOAD: memset(radio_test_ram + EDIT_BUFFER, 0, 93); return 0;
    case BAND_DEFAULTS: case FM_DEFAULTS: case BAND_STEP: return 0;
    case LOAD_MEMORY: reload_other = a + 1; return 0;
    case SHOW_1: case SHOW_2: case REDRAW: return 0;
    }
    return 0; /* the busy checks */
}
static uint8_t stored[27]; static unsigned stored_n = 1000, stores, clears, flip_at, flip_bits, clear_fails;
uint32_t radio_test_call4(uint32_t fn, uint32_t a, uint32_t b, uint32_t n, uint32_t side)
{
    uint8_t *m = radio_test_ram, *r = m + EDIT_BUFFER;
    uint32_t f = (uint32_t)r[0] << 24 | (uint32_t)r[1] << 16 | (uint32_t)r[2] << 8 | r[3], o = (uint32_t)r[5] << 16 | (uint32_t)r[6] << 8 | r[7];
    assert(fn == EDIT_STORE && b == 1 && n < 1000 && side < 2);
    if (a) { clears++; if (clear_fails) return 0; m[EMPTY_MAP + n / 8] |= (uint8_t)(1u << (n & 7)); m[BANK_TABLE + 2 * n] = 0x1f; m[BANK_TABLE + 2 * n + 1] = 0xff; return 0; }
    stores++; stored_n = n; m[EMPTY_MAP + n / 8] &= (uint8_t)~(1u << (n & 7));
    f /= r[8] & 15 ? 6250 : 5000; o /= r[8] >> 4 ? 6250 : 5000;
    memset(stored, 0, 27); stored[0] = (uint8_t)((r[8] & 15) << 5 | r[8] >> 4 << 2 | f >> 16); stored[1] = (uint8_t)(f >> 8); stored[2] = (uint8_t)f;
    stored[3] = (uint8_t)(o >> 8); stored[4] = (uint8_t)o; memcpy(stored + 11, r + 41, 16);
    stored[5] = r[13]; stored[6] = (uint8_t)((r[14] & 0xf0) | r[9]); stored[7] = r[15]; stored[10] = (uint8_t)(r[14] << 4 | (r[12] & 0x0c));
    if (flip_bits) stored[flip_at] ^= (uint8_t)flip_bits;
    m[BANK_TABLE + 2 * n] = r[91] & 31; m[BANK_TABLE + 2 * n + 1] = r[92];
    radio_test_call(SKIP_SET, r[90], n, 0); return 0;
}
static unsigned eeprom_reads;
void radio_test_eeprom(uint32_t at, uint8_t *to, uint32_t n)
{
    static const uint8_t m89[27] = {0x01, 0x59, 0xcd, 3, 0xe8, 0x34, 0xd0, 0, 0, 0xe4, 0x18, 'W','B','7','D','O','B',
        ' ',' ',' ',' ',' ',' ',' ',' ',' ',' '};
    eeprom_reads++;
    if (at == stored_n * 49) { memcpy(to, stored, n); return; }
    assert(at % 49 == 0 && at < 49000 && n == 27);
    memcpy(to, m89, n);
    if (at == 200 * 49) { to[0] = 0x21; to[1] = 0x16; to[2] = 0xc1; }  /* 6.25 kHz steps: 446.00625 */
}
static void bank(unsigned n, uint8_t bk, uint8_t ch)
{
    radio_test_ram[BANK_TABLE + 2 * n] = bk; radio_test_ram[BANK_TABLE + 2 * n + 1] = ch;
    radio_test_ram[EMPTY_MAP + n / 8] &= (uint8_t)~(1u << (n & 7));
}
int main(void)
{
    uint8_t *m = radio_test_ram;
    memset(m + EMPTY_MAP, 0xff, 125); memset(m + BANK_TABLE, 0xff, 2000);
    bank(89, 0, 73); bank(200, 0x23, 0); bank(500, 0x1f, 0xff);
    m[0xce9] = 4; m[0x12335] = 3;

    assert(!radio_set(RADIO_SET_HZ, 0, 146520000) && hz[0] == 146520000 && saved == 1);
    assert(!radio_set(RADIO_SET_HZ, 1, 446006250) && hz[1] == 446006250 && mode[1] == 1); /* leaves memory mode */
    static const uint32_t bad[] = {0, 146520001, 99995000, 600000000, 0xffffffff};
    for (unsigned i = 0; i < 5; i++) assert(radio_set(RADIO_SET_HZ, 0, bad[i]) == RADIO_SET_REFUSED);
    assert(hz[0] == 146520000 && saved == 2);

    assert(!radio_set(RADIO_SET_MEMORY, 0, 89) && memory[0] == 89 && bank_mode[0]);        /* opens its bank */
    assert(m[0x12335] == 0 && m[0x1233f] == 73);
    assert(!radio_set(RADIO_SET_BANK, 0, 3u << 8) && memory[0] == 200 && m[0x12335] == 3);
    assert(!radio_set(RADIO_SET_MEMORY, 0, 500) && memory[0] == 500 && !bank_mode[0]);     /* in no bank */
    assert(!radio_set(RADIO_SET_MEMORY, 0, 89) && memory[0] == 89 && !bank_mode[0]);
    writes = 0;
    assert(radio_set(RADIO_SET_MEMORY, 0, 90) == RADIO_SET_REFUSED);                       /* empty */
    assert(radio_set(RADIO_SET_MEMORY, 0, 1000) == RADIO_SET_REFUSED);
    assert(radio_set(RADIO_SET_BANK, 0, 74) == RADIO_SET_REFUSED && radio_set(RADIO_SET_BANK, 0, ~0u) == RADIO_SET_REFUSED);
    assert(radio_set(RADIO_SET_BANK, 0, 0x1fffu) == RADIO_SET_REFUSED);
    assert(radio_set(RADIO_SET_MODE, 0, 2) == RADIO_SET_REFUSED && radio_set(0, 0, 0) == RADIO_SET_REFUSED);
    assert(radio_set(RADIO_SET_MODE, 2, 0) == RADIO_SET_REFUSED && !writes);
    assert(!radio_set(RADIO_SET_MODE, 0, RADIO_MODE_VFO) && mode[0] == 1 && writes == 1);
    assert(!radio_set(RADIO_SET_MODE, 0, RADIO_MODE_VFO) && writes == 1);                  /* already there */
    assert(!radio_set(RADIO_SET_MODE, 0, RADIO_MODE_MEMORY) && mode[0] == 2);

    /* Nothing moves while transmitting, off the Home screen or during a scan. */
    writes = 0;
    static const struct { uint32_t at; uint8_t v; } block[] = {{0x12422, 0x80}, {0x11fdd, 1}, {0xce9, 6}, {0x11040, 1}, {0x13983, 1}};
    for (unsigned i = 0; i < 5; i++) {
        uint8_t old = m[block[i].at]; m[block[i].at] = block[i].v;
        assert(radio_set(RADIO_SET_HZ, 0, 146520000) == RADIO_SET_BUSY); m[block[i].at] = old;
    }
    static const uint32_t checks[] = {0xfff117ad, 0xfff5bde1, 0xfff464d0, 0xfff292a3, 0xfff52235, 0xfff0cbb1, 0xfff4e6c6, 0xfff4e6ed};
    for (unsigned i = 0; i < 8; i++) { busy_fn = checks[i]; assert(radio_set(RADIO_SET_HZ, 0, 146520000) == RADIO_SET_BUSY); }
    busy_fn = 0;
    m[0x1c3c8] = 1; m[0x1c3c9] = 1; m[0x1c3ca] = 1;                                        /* APRS owns B */
    assert(radio_set(RADIO_SET_HZ, 1, 146520000) == RADIO_SET_REFUSED && !writes);
    assert(!radio_set(RADIO_SET_HZ, 0, 146520000));

    /* Power, duplex, tone, skip, monitor and scan. */
    mode[0] = 1; mode[1] = 2; memory[1] = 89; writes = saved = 0; m[0x1c3c9] = 0;
    assert(!radio_set(RADIO_SET_POWER, 1, 2) && power_calls == 1);
    assert(radio_set(RADIO_SET_POWER, 0, 3) == RADIO_SET_REFUSED && power_calls == 1);
    uint8_t *rec = m + WORK + 57;
    rec[12] = 0xf3; rec[14] = 0xa7;
    assert(!radio_set(RADIO_SET_DUPLEX, 1, 1) && rec[12] == 0xf7 && saved == 1);
    assert(!radio_set(RADIO_SET_DUPLEX, 1, 2) && rec[12] == 0xfb);
    assert(!radio_set(RADIO_SET_DUPLEX, 1, 0) && rec[12] == 0xf3);
    assert(radio_set(RADIO_SET_DUPLEX, 1, 3) == RADIO_SET_REFUSED && rec[12] == 0xf3);
    static const uint8_t tones[] = {0, 1, 3, 5};
    for (unsigned t = 0; t < 4; t++) assert(!radio_set(RADIO_SET_TONE, 1, t) && rec[14] == (0xa0 | tones[t]));
    assert(toned == 4 && radio_set(RADIO_SET_TONE, 1, 4) == RADIO_SET_REFUSED);
    fm_mode = 5; assert(radio_set(RADIO_SET_TONE, 1, 1) == RADIO_SET_REFUSED && rec[14] == 0xa5); fm_mode = 0; /* DV */
    mode[1] = 0; assert(radio_set(RADIO_SET_DUPLEX, 1, 1) == RADIO_SET_REFUSED); mode[1] = 2;           /* DR */
    assert(!radio_set(RADIO_SET_SKIP, 1, 1) && skip_calls == 1 && m[SKIP_MAP + 11] == 2);
    assert(!radio_set(RADIO_SET_SKIP, 1, 1) && skip_calls == 1);                           /* no rewrite */
    assert(!radio_set(RADIO_SET_SKIP, 1, 2) && m[PSKIP_MAP + 11] == 2 && !m[SKIP_MAP + 11]);
    assert(!radio_set(RADIO_SET_SKIP, 1, 0) && skip_calls == 3 && !m[PSKIP_MAP + 11]);
    assert(radio_set(RADIO_SET_SKIP, 1, 3) == RADIO_SET_REFUSED);
    assert(radio_set(RADIO_SET_SKIP, 0, 1) == RADIO_SET_REFUSED);                           /* VFO */
    memory[1] = 90; assert(radio_set(RADIO_SET_SKIP, 1, 1) == RADIO_SET_REFUSED); memory[1] = 89; /* empty */
    assert(!radio_set(RADIO_SET_MONITOR, 0, 1) && (m[0x1397f] & 0x40));
    unsigned before = writes;
    assert(!radio_set(RADIO_SET_MONITOR, 0, 1) && writes == before);
    assert(!radio_set(RADIO_SET_MONITOR, 0, 0) && !(m[0x1397f] & 0x40));
    assert(radio_set(RADIO_SET_MONITOR, 0, 2) == RADIO_SET_REFUSED);
    scan_fails = 1; assert(radio_set(RADIO_SET_SCAN, 0, 1) == RADIO_SET_REFUSED); scan_fails = 0;
    assert(!radio_set(RADIO_SET_SCAN, 0, 1) && m[0x1397d] == 0x80 && !m[0x1397e]);
    before = writes;
    assert(!radio_set(RADIO_SET_SCAN, 0, 1) && writes == before);
    assert(radio_set(RADIO_SET_DUPLEX, 0, 1) == RADIO_SET_BUSY && radio_set(RADIO_SET_TONE, 0, 1) == RADIO_SET_BUSY);
    busy_fn = 0xfff117ad; assert(!radio_set(RADIO_SET_SCAN, 0, 0) && !m[0x1397d]); busy_fn = 0; /* stop anyway */
    before = writes;
    assert(!radio_set(RADIO_SET_SCAN, 0, 0) && writes == before);
    m[0x12422] = 0x80;
    for (unsigned w = RADIO_SET_POWER; w <= RADIO_SET_MONITOR; w++)
        assert(radio_set(w, 0, 1) == RADIO_SET_BUSY && radio_set(w, 1, 0) == RADIO_SET_BUSY);
    m[0x12422] = 0; m[0x13ed6] = 9; assert(radio_set(RADIO_SET_SCAN, 0, 0) == RADIO_SET_BUSY); m[0x13ed6] = 0;
    m[0x1c3c8] = 1; m[0x1c3c9] = 1; m[0x1c3ca] = 0;
    for (unsigned w = RADIO_SET_POWER + 1; w <= RADIO_SET_TONE_VALUE; w++)
        if (w != RADIO_SET_VOLUME && w != RADIO_SET_SQUELCH && w != 11) assert(radio_set(w, 0, 0) == RADIO_SET_REFUSED);
    assert(writes == before);
    assert(!radio_set(RADIO_SET_POWER, 0, 2) && !radio_set(RADIO_SET_VOLUME, 0, 7) && !radio_set(RADIO_SET_SQUELCH, 0, 3)); /* still the user's */
    m[0x1c3c9] = 0; mode[0] = 2; mode[1] = 2;

    /* Volume and squelch: any level, by one stock step. */
    m[VOLUME] = 100; m[VOLUME + 1] = vol(5); m[SQUELCH] = 1; m[SQUELCH + 1] = sql(9);
    for (unsigned v = 0; v <= 32; v++) {
        steps = 0; assert(!radio_set(RADIO_SET_VOLUME, 0, v) && m[VOLUME] == vol(v) && steps == 1);
        assert(!radio_set(RADIO_SET_VOLUME, 0, v) && steps == 1);
        steps = 0; assert(!radio_set(RADIO_SET_SQUELCH, 0, v) && m[SQUELCH] == sql(v) && steps == 1);
    }
    assert(m[VOLUME + 1] == vol(5) && m[SQUELCH + 1] == sql(9));
    before = writes;
    assert(radio_set(RADIO_SET_VOLUME, 0, 33) == RADIO_SET_REFUSED && radio_set(RADIO_SET_SQUELCH, 1, 33) == RADIO_SET_REFUSED);
    /* Mode: never DV, and stock says where AM goes. */
    fm_mode = 0;
    assert(radio_set(RADIO_SET_OPER, 0, 5) == RADIO_SET_REFUSED && radio_set(RADIO_SET_OPER, 0, 2) == RADIO_SET_REFUSED);
    not_there = 3; assert(radio_set(RADIO_SET_OPER, 0, 3) == RADIO_SET_REFUSED); not_there = 9;
    assert(!radio_set(RADIO_SET_OPER, 0, 0) && writes == before);
    assert(!radio_set(RADIO_SET_OPER, 0, 1) && fm_mode == 1);
    mode[0] = 4; assert(radio_set(RADIO_SET_OPER, 0, 0) == RADIO_SET_REFUSED); mode[0] = 2;
    /* Tone values: only their own bits. */
    memset(m + WORK, 0xff, 57); 
    assert(!radio_set(RADIO_SET_TONE_VALUE, 0, 1 << 8 | 0) && m[WORK + 13] == 0x03 && m[WORK + 14] == 0xff);
    assert(!radio_set(RADIO_SET_TONE_VALUE, 0, 2 << 8 | 33) && m[WORK + 13] == 0x02 && m[WORK + 14] == 0x1f);
    assert(!radio_set(RADIO_SET_TONE_VALUE, 0, 3 << 8 | 103) && m[WORK + 15] == 103 && m[WORK + 14] == 0x1f && m[WORK + 16] == 0xff);
    assert(radio_set(RADIO_SET_TONE_VALUE, 0, 1 << 8 | 50) == RADIO_SET_REFUSED && radio_set(RADIO_SET_TONE_VALUE, 0, 3 << 8 | 104) == RADIO_SET_REFUSED);
    assert(radio_set(RADIO_SET_TONE_VALUE, 0, 0) == RADIO_SET_REFUSED && radio_set(RADIO_SET_TONE_VALUE, 0, 4 << 8) == RADIO_SET_REFUSED);
    fm_mode = 3; assert(radio_set(RADIO_SET_TONE_VALUE, 0, 1 << 8) == RADIO_SET_REFUSED); fm_mode = 0;
    /* Step: VFO only, stock says which fit, saved only on a change. */
    { uint8_t *k = m + WORK; int s0 = saved; k[0] = 0x11; k[1] = 0x22; k[2] = 0x33; k[3] = 0x44; k[10] = 0;
      assert(mode[0] == 2 && radio_set(RADIO_SET_STEP, 0, 5) == RADIO_SET_REFUSED);
      mode[0] = 1;
      assert(radio_set(RADIO_SET_STEP, 0, 3) == RADIO_SET_REFUSED && radio_set(RADIO_SET_STEP, 0, 261) == RADIO_SET_REFUSED);
      assert(!k[10] && saved == s0 && !step_fits);
      assert(!radio_set(RADIO_SET_STEP, 0, 5) && k[10] == 5 && k[9] == 0xff && k[11] == 0xff && saved == s0 + 1 && step_fits == 1);
      assert(!radio_set(RADIO_SET_STEP, 0, 5) && saved == s0 + 1);
      m[0xa92] = 8; assert(!radio_set(RADIO_SET_STEP, 0, 6) && k[10] == 6 && step_fits == 1); m[0xa92] = 0; mode[0] = 2; }
    before = writes; m[0x12422] = 0x80;
    assert(radio_set(RADIO_SET_STEP, 0, 1) == RADIO_SET_BUSY);
    for (unsigned w = RADIO_SET_VOLUME; w <= RADIO_SET_TONE_VALUE; w++) assert(radio_set(w, 0, 1) == RADIO_SET_BUSY);
    m[0x12422] = 0; assert(writes == before);

    /* The request block: grant and a live module are required, and it runs once. */
    writes = 0; m[COMP(set_what)] = RADIO_SET_HZ; m[COMP(set_state)] = LINK_SET_REQUESTED;
    m[COMP(set_value)] = 0x08; m[COMP(set_value) + 1] = 0x9b; m[COMP(set_value) + 2] = 0x37; m[COMP(set_value) + 3] = 0x70;
    calls = 0; radio_set_tick(); assert(!calls && m[COMP(set_state)] == LINK_SET_REQUESTED);
    memcpy(m + LINK_COMP_ADDR, "LCB1", 4); m[0x1c00e] = 1;
    radio_set_tick(); assert(!calls && m[COMP(set_state)] == LINK_SET_DONE && m[COMP(set_result)] == RADIO_SET_UNAUTHORIZED);
    m[COMP(grant_left) + 3] = 1; m[COMP(set_state)] = LINK_SET_REQUESTED;
    radio_set_tick(); assert(hz[0] == 144390000 && m[COMP(set_state)] == LINK_SET_DONE && !m[COMP(set_result)]);
    calls = 0; radio_set_tick(); assert(!calls);
    /* The list: one stored record per pass and body, and it waits for the module. */
    {
        const uint8_t *b = m + LINK_LIST_ADDR;
        static const unsigned want[] = {89, 200, 300, 301, 500};
        unsigned i, from = 0;
        bank(300, 25, 0); bank(301, 25, 1);
        m[COMP(set_what)] = RADIO_SET_LIST; memset(m + COMP(set_value), 0, 4); m[COMP(set_state)] = LINK_SET_REQUESTED;
        eeprom_reads = 0; radio_set_tick(); assert(m[COMP(set_state)] == LINK_SET_DONE && !m[COMP(set_result)] && !eeprom_reads);
        for (i = 0; i < 5; i++) {
            if (i == 2) { m[0x12422] = 0x80; radio_set_tick(); assert(eeprom_reads == i && !m[COMP(list_len)]); m[0x12422] = 0; }
            radio_set_tick(); radio_set_tick(); radio_set_tick();         /* not sent yet: nothing overwritten */
            assert(eeprom_reads == i + 1 && m[COMP(list_len)] == 28 && m[COMP(list_type)] == LINK_LIST_MEMORIES);
            assert((unsigned)(b[0] << 8 | b[1]) == from && (unsigned)(b[4] << 8 | b[5]) == want[i]);
            from = want[i] + 1; assert((unsigned)(b[2] << 8 | b[3]) == from);
            uint32_t f = (uint32_t)b[8] << 24 | (uint32_t)b[9] << 16 | (uint32_t)b[10] << 8 | b[11];
            assert(f == (i == 1 ? 446006250u : 442625000u) && !memcmp(b + 12, "WB7DOB          ", 16));
            if (i == 0) assert(b[6] == 0 && b[7] == 73);
            if (i == 1) assert(b[6] == 3 && b[7] == 0);                   /* flag bits dropped */
            if (i == 4) assert(b[6] == 0x1f);                             /* in no bank */
            m[COMP(list_len)] = 0;
        }
        radio_set_tick(); assert(m[COMP(list_len)] == 4 && b[2] == 0xff && b[3] == 0xff && eeprom_reads == 5 && !list.on);
        m[COMP(list_len)] = 0; radio_set_tick(); assert(!m[COMP(list_len)]);
        bank(999, 0, 99); assert(list_start(999, 0) == 0); radio_set_tick();
        assert(m[COMP(list_len)] == 28 && b[2] == 0xff && b[3] == 0xff && !list.on); m[COMP(list_len)] = 0;
        list_start(0, 0); m[COMP(grant_left) + 3] = 0; radio_set_tick(); assert(!list.on && !m[COMP(list_len)]);   /* grant ended */
        assert(list_start(1000, 0) == RADIO_SET_REFUSED);
    }
    {   /* The settings, 12 a body, through the same request block. */
        const uint8_t *b = m + LINK_LIST_ADDR;
        unsigned id = 0, i, bodies = 0;
        for (i = 5; i < 256; i++) m[0x138a2 + i] = (uint8_t)(i ^ 0x5a);
        m[0x13a50] = 1; m[0x13b86] = 0xea; m[0x13b87] = 0x56; m[0x9f4] = 77;
        m[COMP(grant_left) + 3] = 1; m[COMP(set_what)] = RADIO_SET_SETTINGS; memset(m + COMP(set_value), 0, 4);
        eeprom_reads = 0; writes = 0; m[COMP(set_state)] = LINK_SET_REQUESTED; radio_set_tick(); assert(!m[COMP(set_result)]);
        do {
            radio_set_tick(); radio_set_tick(); bodies++;
            assert(m[COMP(list_type)] == LINK_LIST_SETTINGS && (unsigned)(b[0] << 8 | b[1]) == id);
            for (i = 0; i < (m[COMP(list_len)] - 4u) / 2u; i++, id++) {
                unsigned v = b[4 + 2 * i] << 8 | b[5 + 2 * i];
                assert(v == (id == 1 ? 1u : id == 2 ? 0xea56u : id < 5 ? 0u : (id ^ 0x5a)));
            }
            assert((unsigned)(b[2] << 8 | b[3]) == (id < 256 ? id : 0xffffu));
            m[COMP(list_len)] = 0;
        } while (id < 256);
        radio_set_tick(); assert(!m[COMP(list_len)] && bodies == 22 && !writes && !eeprom_reads);
        assert(list_start(256, 1) == RADIO_SET_REFUSED);
        /* Changing one: its byte, its routine, nothing else; never one that could matter to transmitting. */
        #define SET(id, v) radio_set(RADIO_SET_SETTING, 0, (uint32_t)(id) << 8 | (v))
        memset(m + 0x1397d, 0, 8);                             /* the list test ran over the scan state */
        m[0x138a2 + 182] = 0; hooks = 0; busy_fn = 0; m[0xce9] = 4;
        assert(!SET(182, 1) && m[0x138a2 + 182] == 1 && hooks == 1 && hook_id == 182);
        assert(!SET(182, 1) && hooks == 1 && SET(182, 2) == RADIO_SET_REFUSED && m[0x138a2 + 182] == 1);
        assert(SET(121, 0) == RADIO_SET_REFUSED && !SET(121, 1));
        main_side = 1; m[0x138a8] = m[0x138a9] = 3; assert(!SET(6, 10) && m[0x138a9] == 10 && m[0x138a8] == 3 && setting(6) == 10);
        main_side = 0; assert(setting(6) == 3 && SET(6, 11) == RADIO_SET_REFUSED);
        /* APRS on side A does not matter: this is the whole radio's. */
        m[0x1c3c8] = 1; m[0x1c3c9] = 1; m[0x1c3ca] = 0; assert(!SET(182, 0)); m[0x1c3c8] = 0;
        m[0xce9] = 7; assert(SET(182, 1) == RADIO_SET_BUSY && !m[0x138a2 + 182]); m[0xce9] = 4;
        static const uint8_t never[] = {10, 13, 15, 16, 18, 19, 20, 37, 50, 83, 84, 87, 95, 102, 103, 113, 120, 122, 123, 124, 125, 131,
            132, 133, 134, 135, 137, 140, 141, 142, 159, 188, 197, 214, 217, 218, 223, 224, 226, 227, 229, 248, 255};
        hooks = 0;
        for (i = 0; i < sizeof never; i++) assert(!radio_setting_editable(never[i]) && SET(never[i], 1) == RADIO_SET_REFUSED);
        assert(!radio_setting_editable(256 + 182) && radio_set(RADIO_SET_SETTING, 0, 0xffffffffu) == RADIO_SET_REFUSED && !hooks);
        for (i = 0, id = 0; id < 256; id++) i += (unsigned)radio_setting_editable(id);
        assert(i == 47);
    }
    {   /* Storing and clearing a memory (stock's own part of it is run in a simulator, not here). */
        #define EDIT(st, v) radio_set(RADIO_SET_EDIT, (st), (uint32_t)(v))
        uint8_t b[32], all[36] = {0}; uint32_t v[9] = {0, 443550000, 5000000, 1u << 28 | 2u << 26 | 1u << 22 | 12u << 16 | 9u << 8, 0x4e49374f, 0x20554846, 0x20202020, 0x20202020, 0xffff};
        unsigned i, n = 700; busy_fn = 0; m[0xce9] = 4; mode[0] = mode[1] = 1; stores = 0; step_class = 0;
        #define LOAD_ALL() do { record_body(b, n); assert(!EDIT(0, n << 16 | radio_crc(b, 32))); v[0] = n; for (i = 1; i < 9; i++) assert(!EDIT(i, v[i])); \
            for (i = 0; i < 9; i++) edit_put32(all + 4 * i, v[i]); } while (0)
        LOAD_ALL(); assert(b[4] == 1 && !EDIT(9, radio_crc(all, 36)) && stores == 1);
        record_body(b, n); assert(!b[4]);
        assert(EDIT(9, radio_crc(all, 36)) == RADIO_SET_REFUSED && stores == 1);          /* one try */
        LOAD_ALL(); assert(EDIT(9, radio_crc(all, 36) ^ 1) == RADIO_SET_REFUSED);
        record_body(b, n); EDIT(0, n << 16 | (radio_crc(b, 32) ^ 1u)); for (i = 1; i < 9; i++) EDIT(i, v[i]);
        assert(EDIT(9, radio_crc(all, 36)) == RADIO_SET_REFUSED);                         /* not what was shown */
        LOAD_ALL(); EDIT(0, n << 16 | radio_crc(b, 32)); EDIT(1, v[1]); assert(EDIT(9, radio_crc(all, 36)) == RADIO_SET_REFUSED);
        assert(EDIT(0, 1000u << 16) == RADIO_SET_REFUSED && EDIT(1, 0) == RADIO_SET_REFUSED && EDIT(11, 0) == RADIO_SET_REFUSED && stores == 1);
        LOAD_ALL(); m[0xce9] = 7; assert(EDIT(9, radio_crc(all, 36)) == RADIO_SET_BUSY); m[0xce9] = 4;
        mode[1] = 2; memory[1] = n; reload_other = 0; assert(!EDIT(9, radio_crc(all, 36)) && stores == 2 && reload_other == 2);   /* B shows it: reloaded */
        m[0x1c3c8] = 1; m[0x1c3c9] = 1; m[0x1c3ca] = 1; reload_other = 0; LOAD_ALL(); assert(!EDIT(9, radio_crc(all, 36)) && !reload_other); m[0x1c3c8] = 0;   /* not under APRS */
        record_body(b, n); EDIT(0, n << 16 | radio_crc(b, 32)); edit_put32(all, n);
        assert(EDIT(10, radio_crc(all, 4)) == RADIO_SET_REFUSED && !clears); memory[1] = 3;
        EDIT(0, n << 16 | radio_crc(b, 32)); assert(!EDIT(10, radio_crc(all, 4)) && clears == 1);
        record_body(b, n); EDIT(0, n << 16 | radio_crc(b, 32)); assert(EDIT(10, radio_crc(all, 4)) == RADIO_SET_REFUSED && clears == 1);
        /* Written, but not what was asked: never REFUSED, whichever field it is. The other side that shows it is reloaded all the same. */
        assert(RADIO_SET_UNVERIFIED == 7 && (RADIO_SET_UNVERIFIED & 3) == RADIO_SET_REFUSED);
        v[3] = 1u << 28 | 1u << 26 | 3u << 22 | 12u << 16 | 41u << 8 | 77u; v[8] = 2u << 16 | 4u << 8 | 31u; mode[1] = 2;
        LOAD_ALL(); assert(!EDIT(9, radio_crc(all, 36)));
        static const struct { uint8_t at, bits; } wrong[] = {{2, 1}, {0, 0x20}, {4, 1}, {0, 4}, {5, 0x40}, {5, 1}, {6, 0x10}, {6, 1}, {7, 1}, {7, 0x40}, {10, 0x10}, {10, 0x80}, {10, 4}, {10, 8}, {11, 1}, {26, 2}};
        for (unsigned k = 0; k < sizeof wrong / sizeof *wrong; k++) {
            unsigned before = stores;
            flip_at = wrong[k].at; flip_bits = wrong[k].bits; memory[1] = n; reload_other = 0;
            LOAD_ALL(); assert(EDIT(9, radio_crc(all, 36)) == RADIO_SET_UNVERIFIED && stores == before + 1 && reload_other == 2);
            assert(EDIT(9, radio_crc(all, 36)) == RADIO_SET_REFUSED && stores == before + 1);        /* not twice */
        }
        flip_at = 10; flip_bits = 3; LOAD_ALL(); assert(!EDIT(9, radio_crc(all, 36)));               /* bits nobody asked about */
        flip_at = 7; flip_bits = 0x80; LOAD_ALL(); assert(!EDIT(9, radio_crc(all, 36))); flip_bits = 0;
        {   unsigned before = stores; uint32_t was = v[1];                                           /* refused: before anything is written */
            v[1] = 560000000; LOAD_ALL(); assert(EDIT(9, radio_crc(all, 36)) == RADIO_SET_REFUSED); v[1] = was;
            v[8] = 0u << 8 | 73u; LOAD_ALL(); assert(EDIT(9, radio_crc(all, 36)) == RADIO_SET_REFUSED && stores == before); }
        memory[1] = 3; clear_fails = 1; record_body(b, n); EDIT(0, n << 16 | radio_crc(b, 32)); edit_put32(all, n);
        assert(EDIT(10, radio_crc(all, 4)) == RADIO_SET_UNVERIFIED && clears == 2); clear_fails = 0;
        m[COMP(list_len)] = 0; list.on = 0; assert(!record_send(89) && m[COMP(list_len)] == 32 && m[COMP(list_type)] == LINK_LIST_RECORD && m[LINK_LIST_ADDR + 1] == 89 && m[LINK_LIST_ADDR + 5 + 11] == 'W');
        assert(record_send(89) == RADIO_SET_BUSY && record_send(1000) == RADIO_SET_REFUSED);
    }
    puts("radio set: ok");
    return 0;
}
