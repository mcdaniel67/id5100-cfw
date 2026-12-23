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
uint32_t radio_test_call(uint32_t fn, uint32_t a, uint32_t b, uint32_t c)
{
    calls++;
    if (fn == busy_fn) return 1;
    switch (fn) {
    case MODE_OF: return mode[a];
    case BANK_MODE: return bank_mode[a];
    case OUT_OF_RANGE: return a > 550000000u;
    case BAND_OF: return 2;
    case STEP_CLASS: assert(b == 2); return 7;
    case SWITCH_MODE: writes++; mode[b] = a + 1; return 0;
    case VFO_ENTRY: writes++; assert(b == 7 && mode[c] == 1); hz[c] = a; return 0;
    case VFO_CHANGED: assert(b == 1); return 0;
    case VFO_SAVE: saved++; return 0;
    case OPEN_BANK: writes++; radio_test_ram[0x12335 + b] = (uint8_t)a; return 0;
    case SET_BANK_LAST: assert(b == radio_test_ram[0x12335 + c]); radio_test_ram[0x1233f + 26 * c + b] = (uint8_t)a; return 0;
    case SET_MEMORY: writes++; assert(mode[b] == 2); memory[b] = a; return 0;
    case GO_MEMORY: writes++; mode[b] = 2; bank_mode[b] = 0; memory[b] = a; return 0;
    case LOAD_MEMORY: case SHOW_1: case SHOW_2: case REDRAW: return 0;
    }
    return 0; /* the busy checks */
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

    /* The request block: grant and a live module are required, and it runs once. */
    writes = 0; m[COMP(set_what)] = RADIO_SET_HZ; m[COMP(set_state)] = LINK_SET_REQUESTED;
    m[COMP(set_value)] = 0x08; m[COMP(set_value) + 1] = 0x9b; m[COMP(set_value) + 2] = 0x37; m[COMP(set_value) + 3] = 0x70;
    calls = 0; radio_set_tick(); assert(!calls && m[COMP(set_state)] == LINK_SET_REQUESTED);
    memcpy(m + LINK_COMP_ADDR, "LCB1", 4); m[0x1c00e] = 1;
    radio_set_tick(); assert(!calls && m[COMP(set_state)] == LINK_SET_DONE && m[COMP(set_result)] == RADIO_SET_UNAUTHORIZED);
    m[COMP(grant_left) + 3] = 1; m[COMP(set_state)] = LINK_SET_REQUESTED;
    radio_set_tick(); assert(hz[0] == 144390000 && m[COMP(set_state)] == LINK_SET_DONE && !m[COMP(set_result)]);
    calls = 0; radio_set_tick(); assert(!calls);
    puts("radio set: ok");
    return 0;
}
