#include <stdlib.h>
/* Radio API (main/radio_api.h): requests, replies and refusals, no radio. */
#include <assert.h>
static int room = 1;
#define RADIO_BOOK_ALLOC(n) (room ? malloc(n) : NULL)
#include "main/radio_api.h"

static struct radio_view v;
static struct rin r;
static char out[RADIO_REPLY_MAX];
static const char *ask(const char *q, uint32_t now) {
    unsigned n = radio_api(&v, &r, (const uint8_t *)q, (unsigned)strlen(q), out, sizeof out, now);
    assert(n == strlen(out) && n < sizeof out);
    return out;
}
#define HAS(s) assert(strstr(out, s))
int main(void) {
    uint8_t s[LINK_STATE_LEN] = {LINK_T_STATE, LINK_STATE_V, 4, LINK_STATE_MAIN_B | LINK_STATE_APRS};
    uint8_t *a = s + LINK_STATE_SIDES, *b = a + LINK_STATE_SIDE_LEN;
    memcpy(a, "\x08\x9b\x37\x70\x2f\x00\x01\xf0", 8); memcpy(a + 24, "D00   ", 6);
    memcpy(b, "\x1a\x61\xeb\xe8\x27\x01\x00\xe6" "WB7\"DOB\\       " "\x01" "A73   \x00\x59", 32);

    ask("status", 0); HAS("\"remote\":0"); HAS("\"result\":\"none\""); assert(!strstr(out, "\"hz\""));
    /* Unknown MAIN results must never look like a successful write or invite a retry. */
    for (unsigned byte = 0; byte <= UINT8_MAX; ++byte) {
        static const char *const known[] = {"applied", "remote_off", "busy", "refused"};
        struct rin reply = {.last_id = 1, .last_result = byte};
        char expected[48];
        snprintf(expected, sizeof expected, "\"result\":\"%s\"", byte < 4 ? known[byte] : "unverified");
        radio_status(&v, &reply, out, sizeof out, 0);
        HAS(expected);
        reply.last_id = 0;
        radio_status(&v, &reply, out, sizeof out, 0);
        HAS("\"result\":\"none\"");
    }
    ask("dial a 1", 0); HAS("remote_off"); assert(r.state == RIN_EMPTY);

    radio_state(&v, s, 1000);
    ask("status\n", 1100);
    HAS("\"remote\":1"); HAS("\"main\":\"b\""); HAS("\"aprs\":{\"on\":1,\"side\":\"a\",\"beacon\":0}");
    HAS("\"a\":{\"hz\":144390000,\"mode\":\"aprs\",\"name\":\"N AMERICA\",\"memory\":\"\",\"channel\":null,\"busy\":0,\"signal_raw\":496}");
    HAS("\"b\":{\"hz\":442625000,\"mode\":\"memory\",\"name\":\"WB7\\\"DOB\\\\       ?\",\"memory\":\"A73\",\"channel\":89,\"busy\":1");

    /* APRS started from a memory: its own channel shows, not the memory underneath. */
    { struct radio_view w = v; uint8_t *p = w.s + LINK_STATE_SIDES;
      p[4] = 0x27; memcpy(p, "\x08\x9a\x9b\x30", 4); memcpy(p + 8, "WA7SRT          A03   \x00\x03", 24);
      assert(radio_status(&w, &r, out, sizeof out, 1100));
      HAS("\"a\":{\"hz\":144350000,\"mode\":\"aprs\",\"name\":\"PUGET VHF\",\"memory\":\"\",\"channel\":null");
      w.s[LINK_STATE_FLAGS] = LINK_STATE_MAIN_B; radio_status(&w, &r, out, sizeof out, 1100);
      HAS("\"mode\":\"memory\",\"name\":\"WA7SRT"); }

    /* The longest possible reply still fits. */
    { struct radio_view w = v; memset(w.s + 2, 0xff, LINK_STATE_LEN - 2);
      uint8_t *p = w.s + LINK_STATE_SIDES;
      for (int i = 0; i < 2; i++, p += LINK_STATE_SIDE_LEN) { p[4] = 0x27; memset(p + 8, '"', 22); p[30] = 0xff; }
      struct rin q = {.last_id = 65535, .last_result = 1};
      assert(radio_status(&w, &q, out, sizeof out, 3999) == strlen(out) && strlen(out) < sizeof out - 1); }

    ask("dial a -10", 1100); HAS("\"ok\":1,\"id\":1");
    assert(r.cls == 0x40 && (int8_t)r.code == -10 && r.state == RIN_READY);
    ask("dial a 1", 1200); HAS("busy");                     /* never replaces a waiting click */
    r.state = RIN_OFFERED; rin_result(&r, 1, LINK_IN_APPLIED);
    ask("status", 1300); HAS("\"last\":{\"id\":1,\"result\":\"applied\"}");
    ask("dial b 2", 1300); HAS("one_step_only");
    ask("dial b -1", 1300); HAS("\"id\":2"); assert(r.cls == 0x41 && r.code == 0xff);
    ask("main a", 1300 + RIN_TTL_MS); HAS("remote_off");    /* stale state counts as off */

    radio_state(&v, s, 5000);
    ask("main b", 5000); HAS("\"id\":0");                   /* already main */
    ask("main a", 5000); HAS("\"id\":3"); assert(r.cls == 4 && r.code == 0x20);
    /* Just after a switch the flag has moved and the screen number has not: the flag decides. */
    r.state = RIN_EMPTY; s[LINK_STATE_SCREEN] = 3; radio_state(&v, s, 5000);
    { struct rin q = r;
      ask("main b", 5000); HAS("\"id\":0");
      ask("main a", 5000); HAS("\"id\":4"); assert(r.cls == 4 && r.code == 0x20);
      r = q; s[LINK_STATE_FLAGS] ^= LINK_STATE_MAIN_B; s[LINK_STATE_SCREEN] = 4; radio_state(&v, s, 5000);
      ask("main a", 5000); HAS("\"id\":0");
      ask("main b", 5000); HAS("\"id\":4"); assert(r.cls == 3 && r.code == 0x20);
      r = q; s[LINK_STATE_FLAGS] ^= LINK_STATE_MAIN_B; }
    r.state = RIN_EMPTY; s[LINK_STATE_SCREEN] = 6; radio_state(&v, s, 5100);
    ask("main a", 5100); HAS("not_home");
    static const char *const bad[] = {"", "dial", "dial ", "dial a", "dial a ", "dial c 1", "dial a 0", "dial a 21",
        "dial a -21", "dial a 1x", "dial a1", "main", "main ", "main c", "main ab", "tx a", "status!",
        "dial a 11111111111111111111111", "Status",
        "tune a", "tune a ", "tune a 146.52", "tune a 1465200000", "tune a -1", "tune c 146520000", "memory a", "memory a 1000",
        "memory a A", "memory a A100", "memory a 7A", "memory a A-1", "memory a [1", "mode a", "mode a fm", "mode a vfo1", "tunea 1"};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) { ask(bad[i], 5100); HAS("bad_request"); }
    assert(radio_api(&v, &r, (const uint8_t *)"main a\0", 7, out, sizeof out, 5100)); HAS("bad_request");
    assert(r.state == RIN_EMPTY);
    ask("tune a 146520000", 5100); HAS("aprs_side"); assert(r.state == RIN_EMPTY);
    ask("tone a off", 5100); HAS("aprs_side"); ask("oper a fm", 5100); HAS("aprs_side"); ask("step a 5", 5100); HAS("aprs_side"); assert(r.state == RIN_EMPTY);
    { static const char *const ok[] = {"power a low", "volume a 9", "squelch a 0"}; /* still the user's */
      for (unsigned i = 0; i < 3; i++) { ask(ok[i], 5100); HAS("\"ok\":1"); assert(r.set); r.state = RIN_EMPTY; } }
    s[LINK_STATE_FLAGS] = LINK_STATE_MAIN_B; radio_state(&v, s, 5100);
    static const struct { const char *q; uint8_t what, side; uint32_t value; } sets[] = {
        {"tune a 146520000", 1, 0, 146520000}, {"tune b 446006250\n", 1, 1, 446006250}, {"memory b 89", 2, 1, 89},
        {"memory a 0", 2, 0, 0}, {"mode a vfo", 3, 0, 0}, {"mode b memory", 3, 1, 1}, {"memory a A73", 4, 0, 73},
        {"memory b z5", 4, 1, 25 << 8 | 5}};
    for (unsigned i = 0; i < sizeof sets / sizeof *sets; i++) {
        ask(sets[i].q, 5100); HAS("\"ok\":1,\"id\":");
        assert(r.set && r.state == RIN_READY && r.cls == sets[i].what && r.code == sets[i].side && r.value == sets[i].value);
        assert(radio_is_request((const uint8_t *)sets[i].q, (unsigned)strlen(sets[i].q)));
        r.state = RIN_EMPTY;
    }
    ask("dial a 1", 5100); assert(!r.set); r.state = RIN_EMPTY;
    v.live = 0; ask("dial a 1", 5100); HAS("remote_off");
    assert(radio_is_request((const uint8_t *)"status", 6) && radio_is_request((const uint8_t *)"dial x", 6) &&
           !radio_is_request((const uint8_t *)"TNC:", 4) && !radio_is_request((const uint8_t *)"stat", 4));
    /* Memories: asked for once, assembled in order, paged, and picked up after a lost frame. */
    {
        static struct radio_book book, was;
        uint8_t f[RADIO_LIST_HEAD + 8 * RADIO_LIST_ENTRY];
        unsigned seen = 0, from = 0, pages = 0;
        v.book = &book; r = (struct rin){0}; radio_state(&v, s, 9000);
        ask("memories", 9000); HAS("bad_request"); ask("memories x", 9000); HAS("bad_request"); ask("memories 1000", 9000); HAS("bad_request");
        ask("memories 0", 9000); assert(!strcmp(out, "{\"v\":1,\"ok\":1,\"memories\":[],\"next\":0}"));
        assert(r.set && r.cls == RADIO_SET_LIST && !r.value); r.state = RIN_EMPTY;
        ask("memories 0", 9100); assert(r.state == RIN_EMPTY);          /* on its way */
        for (unsigned at = 0; at < 24; at += 8) {                        /* numbers 0, 10, 20 ... 230 */
            memset(f, '"', sizeof f); f[0] = 0; f[1] = (uint8_t)(at ? at * 10 - 9 : 0);
            unsigned next = at == 16 ? RADIO_LIST_END : (at + 8) * 10 - 9;
            f[2] = (uint8_t)(next >> 8); f[3] = (uint8_t)next;
            for (unsigned i = 0; i < 8; i++) { uint8_t *e = f + 4 + 24 * i; e[0] = 0; e[1] = (uint8_t)((at + i) * 10); e[2] = i ? 25 : 31; }
            was = book;
            radio_memories(&book, f, sizeof f - 1, 9200); assert(!memcmp(&was, &book, sizeof book));  /* wrong length */
            if (at == 8) { f[1]++; radio_memories(&book, f, sizeof f, 9200); assert(book.count == 8); f[1]--;  /* a gap */
                ask("memories 0", 9200 + RADIO_LIST_STALL_MS + 1); assert(r.set && r.value == 71 && r.state == RIN_READY); r.state = RIN_EMPTY; }
            radio_memories(&book, f, sizeof f, 9200); assert(book.count == at + 8);
            radio_memories(&book, f, sizeof f, 9200); assert(book.count == at + 8);                    /* a repeat */
        }
        radio_state(&v, s, 11000);
        for (;;) {
            char q[20]; const char *p; snprintf(q, sizeof q, "memories %u", from); ask(q, 11000);
            assert(strlen(out) < RADIO_REPLY_MAX - 1); pages++;
            for (p = out; (p = strstr(p, "\"channel\":")); p++) assert((unsigned)atoi(p + 10) == 10 * seen++);
            p = strstr(out, "\"next\":"); assert(p);
            if (p[7] == 'n') break;
            from = (unsigned)atoi(p + 7); assert(pages < 30);
        }
        assert(seen == 24 && pages > 1 && r.state == RIN_EMPTY);
        ask("memories 230", 11000); HAS("\"channel\":230,\"memory\":\"Z34\",\"hz\":572662306"); HAS("\"next\":null");
        ask("memories 0", 11000); HAS("\"channel\":0,\"memory\":\"\"");
        ask("memories reload", 11000); HAS("[],\"next\":0"); assert(r.set && !r.value && !book.count);
        assert(radio_is_request((const uint8_t *)"memories 0", 10));
        r.state = RIN_EMPTY;                                       /* the most a radio can hold */
        for (unsigned at = 0; at < 1000; at += 8) {
            unsigned next = at + 8 == 1000 ? RADIO_LIST_END : at + 8;
            f[0] = (uint8_t)(at >> 8); f[1] = (uint8_t)at; f[2] = (uint8_t)(next >> 8); f[3] = (uint8_t)next;
            for (unsigned i = 0; i < 8; i++) { f[4 + 24 * i] = (uint8_t)((at + i) >> 8); f[5 + 24 * i] = (uint8_t)(at + i); }
            radio_memories(&book, f, sizeof f, 11000);
        }
        assert(book.count == 1000 && !book.truncated);
        ask("memories 999", 11000); HAS("\"channel\":999"); HAS("\"next\":null}");
        for (unsigned i = 0; i < sizeof book.block / sizeof *book.block; i++) { free(book.block[i]); book.block[i] = 0; }
        ask("memories reload", 11000); r.state = RIN_EMPTY; room = 0;
        f[0] = f[1] = f[2] = 0; f[3] = 8; radio_memories(&book, f, sizeof f, 11000);
        ask("memories 0", 11000); HAS("[],\"next\":null,\"truncated\":1}"); assert(r.state == RIN_EMPTY);
    }
    /* Version 3 STATE, the soft-key bar, the new settings. */
    {
        static uint8_t block[LINK_BLOCK];
        uint8_t t[LINK_STATE3_LEN] = {LINK_T_STATE, LINK_STATE_V3, 3, 0};
        memcpy(t + LINK_STATE_SIDES, a, 2 * LINK_STATE_SIDE_LEN);
        uint8_t *xa = t + LINK_STATE_LEN, *xb = xa + LINK_STATE_EXT_SIDE_LEN;
        memcpy(xa, "\x00\x09\x27\xc0\x00\x00\x00\x00\x04\x20\x01", 11);        /* -600 kHz, TONE 88.5 */
        memcpy(xb, "\x00\x4c\x4b\x40\x00\x00\x00\x00\x08\x00\xc3", 11); xb[11] = 1; xb[12] = 2; /* +5 MHz, TSQL */
        t[LINK_STATE_POWER] = 2; t[LINK_STATE_POWER + 1] = 0; t[LINK_STATE_SCAN] = 1;
        memcpy(block + RADIO_FBAR, "F-3  DUP  TONE REC  SCOPEAPRS ", 30);
        v = (struct radio_view){.book = v.book}; r = (struct rin){0};
        ask("keys", 20000); HAS("remote_off");
        radio_state(&v, t, 20000);
        ask("keys", 20000); HAS("\"error\":\"busy\"");                 /* no screen yet */
        v.block = block;
        ask("status", 20000);
        HAS("\"scan\":\"a\",\"a\":{"); HAS("\"power\":\"high\",\"duplex\":\"minus\",\"offset_hz\":600000,\"tone\":\"tone\",\"tone_hz\":88.5,\"step\":\"5\",\"monitor\":0}");
        HAS("\"power\":\"low\",\"duplex\":\"plus\",\"offset_hz\":5000000,\"tone\":\"tsql\",\"tone_hz\":100.0,\"skip\":\"pskip\",\"monitor\":1}}");
        { struct radio_view w = v; memset(w.s + 4, 0xff, LINK_STATE3_LEN - 4);
          uint8_t *p = w.s + LINK_STATE_SIDES;
          for (int i = 0; i < 2; i++, p += LINK_STATE_SIDE_LEN) { p[4] = 0x27; memset(p + 8, '"', 22); }
          for (int i = 0; i < 2; i++) { uint8_t *x = w.s + LINK_STATE_LEN + 13 * i; x[5] = 0; x[8] = 4; x[9] = 49 << 2; x[10] = 1; x[12] = 2; }
          struct rin q = {.last_id = 65535, .last_result = 1};
          assert(radio_status(&w, &q, out, sizeof out, 20000) == strlen(out) && strlen(out) < sizeof out - 1); }

        ask("keys", 20000);
        assert(!strcmp(out, "{\"v\":1,\"ok\":1,\"page\":\"F-3\",\"keys\":[{\"label\":\"DUP\",\"slot\":2,\"press\":1},"
            "{\"label\":\"TONE\",\"slot\":3,\"press\":1},{\"label\":\"REC\",\"slot\":4,\"press\":1},"
            "{\"label\":\"SCOPE\",\"slot\":5,\"press\":1},{\"label\":\"APRS\",\"slot\":6,\"press\":1}]}"));
        static const char *const txk[] = {"press DTMF", "press VOICE", "press T-CALL"}, *const off[] = {"press PTT", "press DSQL", "press dup"};
        for (unsigned i = 0; i < 3; i++) { ask(txk[i], 20000); HAS("\"error\":\"tx_key\""); }
        for (unsigned i = 0; i < 3; i++) { ask(off[i], 20000); HAS("\"error\":\"blocked\""); }
        ask("press MW", 20000); HAS("writes_memory");
        ask("press V/M", 20000); HAS("not_shown");
        ask("press ", 20000); HAS("bad_request"); ask("press", 20000); HAS("bad_request");
        assert(r.state == RIN_EMPTY);
        ask("press DUP", 20000); HAS("\"id\":1"); assert(r.cls == 3 && r.code == 0x13 && !r.set);
        r.state = RIN_EMPTY;
        ask("press F", 20100); HAS("busy");                               /* the bar may be old */
        ask("press F", 20500); HAS("\"id\":2"); assert(r.code == 0x12); r.state = RIN_EMPTY;
        ask("press APRS", 21000); HAS("\"id\":3"); assert(r.code == 0x17); r.state = RIN_EMPTY;

        memcpy(block + RADIO_FBAR, "F-1  V/M  CALL MW   SCAN MONI ", 30);
        ask("keys", 21000); HAS("{\"label\":\"MW\",\"slot\":4,\"press\":0,\"why\":\"writes_memory\"}");
        memcpy(block + RADIO_FBAR, "F-2  SKIP DTMF VOICE     \xf2 \xf1  ", 30);
        ask("keys", 21000); HAS("{\"label\":\"DTMF\",\"slot\":3,\"press\":0,\"why\":\"tx\"}");
        HAS("\"VOICE\",\"slot\":4,\"press\":0,\"why\":\"tx\""); assert(!strstr(out, "\"slot\":5")); HAS("\"slot\":6,\"press\":0");
        assert(radio_touch_allowed(&v, 3, 0x13) && !radio_touch_allowed(&v, 4, 0x14) && !radio_touch_allowed(&v, 1, 0x15));
        assert(radio_touch_allowed(&v, 3, 0x16) && !radio_touch_allowed(&v, 3, 0x17) && radio_touch_allowed(&v, 3, 0x12));
        assert(radio_touch_allowed(&v, 6, 0x14) && radio_touch_allowed(&v, 3, 0x20));

        t[LINK_STATE_OVERLAY] = 1; radio_state(&v, t, 22000);
        ask("keys", 22000); HAS("not_home"); ask("press F", 22000); HAS("not_home");
        t[LINK_STATE_OVERLAY] = 0; t[LINK_STATE_SCREEN] = 6; radio_state(&v, t, 22000);
        ask("keys", 22000); HAS("not_home"); ask("press F", 22000); HAS("not_home"); ask("press MW", 22000); HAS("writes_memory");
        /* back: the arrow on a pop-up, MENU on an entry screen or another page, nothing on Home. */
        static const struct { uint8_t overlay, screen, cls, code; } leave[] = {{1, 4, 1, 0x77}, {2, 4, 4, 1}, {0, 6, 6, 1}, {0, 0x1d, 0x1d, 1}};
        for (unsigned i = 0; i < 4; i++) {
            r.state = RIN_EMPTY; v.keyed = 0;
            t[LINK_STATE_OVERLAY] = leave[i].overlay; t[LINK_STATE_SCREEN] = leave[i].screen; radio_state(&v, t, 22000);
            ask("back", 22000); HAS("\"ok\":1"); assert(r.cls == leave[i].cls && r.code == leave[i].code && r.state == RIN_READY);
            ask("back", 22000); HAS("busy");
        }
        r.state = RIN_EMPTY; v.keyed = 0; t[LINK_STATE_OVERLAY] = 0; t[LINK_STATE_SCREEN] = 4; radio_state(&v, t, 22000);
        ask("back", 22000); HAS("\"id\":0}"); assert(r.state == RIN_EMPTY); ask("back x", 22000); HAS("bad_request");

        t[LINK_STATE_SCREEN] = 3; radio_state(&v, t, 23000);
        static const struct { const char *q; uint8_t what, side; uint32_t value; } more[] = {
            {"power a low", RADIO_SET_POWER, 0, 0}, {"power b high", RADIO_SET_POWER, 1, 2},
            {"duplex a minus", RADIO_SET_DUPLEX, 0, 1}, {"duplex b off", RADIO_SET_DUPLEX, 1, 0},
            {"tone a dtcs", RADIO_SET_TONE, 0, 3}, {"tone b tsql", RADIO_SET_TONE, 1, 2},
            {"skip a pskip", RADIO_SET_SKIP, 0, 2}, {"scan a on", RADIO_SET_SCAN, 0, 1},
            {"monitor b off", RADIO_SET_MONITOR, 1, 0},
            {"volume a 0", RADIO_SET_VOLUME, 0, 0}, {"volume b 32", RADIO_SET_VOLUME, 1, 32}, {"squelch a 7", RADIO_SET_SQUELCH, 0, 7},
            {"step a 5", RADIO_SET_STEP, 0, 0}, {"step b 12.5", RADIO_SET_STEP, 1, 5}, {"step a auto", RADIO_SET_STEP, 0, 14},
            {"oper a fm", RADIO_SET_OPER, 0, 0}, {"oper b fm-n", RADIO_SET_OPER, 1, 1}, {"oper a am", RADIO_SET_OPER, 0, 3}, {"oper a am-n", RADIO_SET_OPER, 0, 4},
            {"tonevalue a tone 67.0", RADIO_SET_TONE_VALUE, 0, 0x100}, {"tonevalue b tsql 254.1", RADIO_SET_TONE_VALUE, 1, 0x231},
            {"tonevalue a tsql 100.0", RADIO_SET_TONE_VALUE, 0, 0x20c}, {"tonevalue a dtcs 023", RADIO_SET_TONE_VALUE, 0, 0x300}, {"tonevalue b dtcs 754", RADIO_SET_TONE_VALUE, 1, 0x367}};
        for (unsigned i = 0; i < sizeof more / sizeof *more; i++) {
            ask(more[i].q, 23000); HAS("\"ok\":1,\"id\":");
            assert(r.set && r.cls == more[i].what && r.code == more[i].side && r.value == more[i].value);
            assert(radio_is_request((const uint8_t *)more[i].q, (unsigned)strlen(more[i].q)));
            r.state = RIN_EMPTY;
        }
        static const char *const no[] = {"power a", "power a max", "power c low", "duplex a on", "tone a tsql-r",
            "skip a on", "scan a 1", "monitor a", "keys x",
            "volume a 33", "volume a -1", "volume a", "volume a 1x", "squelch b 100", "squelch c 1", "oper a dv", "oper a wfm", "oper a",
            "step a", "step a 9", "step a 100", "step a 12", "step c 5",
            "tonevalue a tone 100", "tonevalue a tone 100.1", "tonevalue a dtcs 24", "tonevalue a dtcs 024", "tonevalue a dtcs", "tonevalue a off 100.0",
            "set", "set 6", "set 6 ", "set x 1", "set 256 1", "set 6 256", "set 6 1x", "set 6 -1", "set -6 1", "set 6  1",
            "settings", "settings x", "settings 256", "settings -1"};
        for (unsigned i = 0; i < sizeof no / sizeof *no; i++) { ask(no[i], 23000); HAS("bad_request"); }
        assert(radio_is_request((const uint8_t *)"keys", 4) && radio_is_request((const uint8_t *)"press F", 7));
        assert(!strstr(out, "volume")); ask("status", 23000); assert(!strstr(out, "volume") && !strstr(out, "oper"));
        ask("set 6 1", 23000); HAS("old_firmware"); ask("settings 0", 23000); HAS("old_firmware"); assert(r.state == RIN_EMPTY);
        /* STATE version 4: mode, DTCS code, levels; then the settings. */
        {
            uint8_t u[LINK_STATE4_LEN]; memcpy(u, t, sizeof t); u[1] = LINK_STATE_V4;
            uint8_t *ua = u + LINK_STATE_LEN, *l = u + LINK_STATE_LEVELS;
            ua[5] = 1; ua[10] = 5; l[0] = 103; l[1] = 0; l[2] = 32; l[4] = 17; ua[13 + 5] = 5;
            radio_state(&v, u, 23500); ask("status", 23500);
            HAS("\"tone\":\"dtcs\",\"dtcs\":\"754\""); HAS("\"oper\":\"fm-n\",\"volume\":0,\"squelch\":32"); HAS("\"oper\":\"dv\",\"volume\":17,\"squelch\":0");
            { struct radio_view w = v; memset(w.s + 4, 0xff, LINK_STATE4_LEN - 4);   /* the longest reply fits */
              uint8_t *q = w.s + LINK_STATE_SIDES;
              for (int i = 0; i < 2; i++, q += LINK_STATE_SIDE_LEN) { q[4] = 0x27; memset(q + 8, '"', 22); }
              for (int i = 0; i < 2; i++) { uint8_t *x = w.s + LINK_STATE_LEN + 13 * i; x[5] = 1; x[8] = 4; x[9] = 49 << 2; x[10] = 1; x[12] = 2; }
              char big[RADIO_REPLY_MAX]; unsigned k = radio_api(&w, &r, (const uint8_t *)"status", 6, big, sizeof big, 23500);
              assert(k < sizeof big && k == strlen(big) && big[k - 1] == '}'); }
            r.state = RIN_EMPTY;
            ask("set 182 1", 23500); HAS("\"ok\":1,\"id\":"); assert(r.set && r.cls == RADIO_SET_SETTING && r.value == (182u << 8 | 1));
            ask("set 182 0", 23500); HAS("busy"); r.state = RIN_EMPTY; assert(radio_is_request((const uint8_t *)"set 182 1", 9));
            ask("settings reload", 23500); HAS("\"from\":0,\"settings\":[],\"next\":0}"); assert(r.set && r.cls == RADIO_SET_SETTINGS && !r.value); r.state = RIN_EMPTY;
            uint8_t f[28];
            #define PAGE(at, len) do { unsigned nx = (at) + 12 >= 256 ? 0xffffu : (at) + 12; f[0] = (uint8_t)((at) >> 8); f[1] = (uint8_t)(at); f[2] = (uint8_t)(nx >> 8); f[3] = (uint8_t)nx; \
                for (unsigned i = 0; i < 12; i++) { f[4 + 2 * i] = 0xff; f[5 + 2 * i] = (uint8_t)((at) + i); } radio_settings(&v, f, len, 23500); } while (0)
            PAGE(12u, 28); assert(!v.setting_next); PAGE(0u, 27); assert(!v.setting_next); PAGE(0u, 28); assert(v.setting_next == 12);
            PAGE(0u, 28); assert(v.setting_next == 12);
            ask("settings 0", 23500); HAS("[65280,65281,"); HAS("65291],\"next\":12}"); assert(r.state == RIN_EMPTY);
            radio_state(&v, u, 23500 + RADIO_LIST_STALL_MS + 1);
            ask("settings 12", 23500 + RADIO_LIST_STALL_MS + 1); HAS("[],\"next\":12"); assert(r.set && r.value == 12); r.state = RIN_EMPTY; /* asked again */
            for (unsigned at = 12; at < 252; at += 12) PAGE(at, 28);
            PAGE(252u, 28); assert(v.setting_next == 252);   /* one past the end */
            PAGE(252u, 12); assert(v.setting_next == 256);
            unsigned seen = 0, from = 0;
            for (int pages = 0; pages < 9; pages++) {
                char q[20]; const char *c; snprintf(q, sizeof q, "settings %u", from); ask(q, 25100);
                assert(strlen(out) < RADIO_REPLY_MAX); c = strchr(out, '['); if (c[1] != ']') for (seen++; *c != ']'; c++) seen += *c == ',';
                if (strstr(out, "\"next\":null")) break;
                from = (unsigned)atoi(strstr(out, "\"next\":") + 7);
            }
            assert(seen == 256 && r.state == RIN_EMPTY);
            assert(radio_is_request((const uint8_t *)"settings 0", 10) && radio_is_request((const uint8_t *)"tonevalue a", 11));
        }
        {   /* The next key waits for the last one to be let go; settings and dials do not. */
            struct rin q; memset(&q, 0, sizeof q); uint8_t wire[64]; const uint8_t seq[4] = {0};
            uint32_t at = 0xffffff80u;                          /* across the clock's wrap */
            rin_key_on(&q, 3, RADIO_SWAP_MAIN, at); assert(rin_offerable(&q, at)); rin_offer(wire, seq, &q, at); rin_result(&q, q.id, LINK_IN_APPLIED);
            rin_key_on(&q, 4, RADIO_SWAP_MAIN, at + 40); assert(!rin_offerable(&q, at + 40) && !rin_offerable(&q, at + 299) && q.state == RIN_READY);
            assert(rin_offerable(&q, at + 300)); rin_offer(wire, seq, &q, at + 300); assert(rin_offerable(&q, at + 300 + RIN_REOFFER_MS)); rin_result(&q, q.id, LINK_IN_APPLIED);
            rin_set(&q, RADIO_SET_POWER, 0, 1, at + 310); assert(rin_offerable(&q, at + 310)); q.state = RIN_EMPTY;
            rin_key_on(&q, LINK_IN_DIAL | 1, 1, at + 310); assert(rin_offerable(&q, at + 310));
        }
        /* An older MAIN: none of the new keys, and no scan. */
        radio_state(&v, s, 24000);
        ask("status", 24000); assert(!strstr(out, "power") && !strstr(out, "scan") && !strstr(out, "monitor"));
        HAS("\"signal_raw\":496},\"b\":{");
    }
    {   /* One memory whole, storing it, clearing it. */
        static struct radio_view e; static struct rin q; uint32_t t = 100000; unsigned i;
        static const uint8_t rec[27] = {0x05, 0x5a, 0x86, 3, 0x20, 12 << 2, 9 << 4 | 1, 0, 0x40, 0xe4, 1 << 4 | 2 << 2, 'N','I','7','O',' ','"','U',' ',' ',' ',' ',' ',' ',' ',' ',' '};
        uint8_t body[32] = {0, 6, 2, 17, 2}, all[36]; char tag[8], cmd[96]; const char *at;
        #define EASK(c) (assert(radio_api(&e, &q, (const uint8_t *)(c), (unsigned)strlen(c), out, sizeof out, t) == strlen(out)), out)
        #define ANSWER(res) do { uint8_t w_[64], z_[4] = {0}; radio_job_step(&e, &q, t); assert(rin_offerable(&q, t)); rin_offer(w_, z_, &q, t); rin_result(&q, q.id, (res)); t += 10; } while (0)
        memcpy(body + 5, rec, 27);
        EASK("channel 6"); HAS("remote_off"); memset(&e, 0, sizeof e);
        s[LINK_STATE_FLAGS] = 0; s[LINK_STATE_SCREEN] = 3; radio_state(&e, s, t);
        EASK("channel 1000"); HAS("bad_request"); EASK("channel x"); HAS("bad_request");
        EASK("channel 6"); HAS("\"pending\":1"); assert(q.cls == RADIO_SET_RECORD && q.value == 6 && q.set);
        EASK("channel 6"); HAS("pending"); ANSWER(LINK_IN_APPLIED);
        body[1] = 7; radio_record(&e, body, 32, t); EASK("channel 6"); HAS("pending"); body[1] = 6;      /* another one's */
        radio_record(&e, body, 32, t); EASK("channel 6"); puts(out);
        HAS("\"empty\":0,\"memory\":\"C17\",\"hz\":443550000,\"name\":\"NI7O \\\"U\",\"mode\":\"fm-n\",\"duplex\":\"plus\",\"offset_hz\":5000000,\"skip\":\"skip\",\"tone\":\"tone\",\"tone_hz\":100.0");
        at = strstr(out, "etag\":\""); memcpy(tag, at + 7, 4); tag[4] = 0;
        static const char *const wrong[] = {"145350000 fm off 0 off - - off", "14535000 fm off 0 off - - off X", "145350000 dv off 0 off - - off X", "145350000 fm up 0 off - - off X",
            "145350000 fm off 0 tone 100.1 - off X", "145350000 fm off 0 dtcs 24 - off X", "145350000 fm off 0 off - a00 off X", "145350000 fm off 0 off - A0 off X", "145350000 fm off 0 off - - no X",
            "145350000 fm off 0 off - - off 12345678901234567", "145350000 fm off -1 off - - off X", "145350000 fm off 0 off - - off A\x7f"};
        for (i = 1; i < sizeof wrong / sizeof *wrong; i++) { snprintf(cmd, sizeof cmd, "write 6 %s %s", tag, wrong[i]); EASK(cmd); HAS("bad_request"); assert(!e.job.on); }
        EASK("write 6 zzzz 145350000 fm off 0 off - - off X"); HAS("bad_request"); EASK("write 6 0000 145350000 fm off 0 off - - off X"); HAS("changed");
        snprintf(cmd, sizeof cmd, "write 7 %s 145350000 fm off 0 off - - off X", tag); EASK(cmd); HAS("changed");
        snprintf(cmd, sizeof cmd, "write 6 %s 145350000 fm minus 600000 tsql 123.0 B05 pskip MY NAME  16 CHAR", tag); EASK(cmd); HAS("\"edit\":6"); assert(e.job.on);
        EASK("status"); HAS("\"edit\":{\"channel\":6,\"state\":\"working\"}"); EASK("dial a 1"); HAS("busy"); EASK("channel 6"); HAS("busy");
        for (i = 0; i <= 9; i++) {
            if (i == 4) { ANSWER(LINK_IN_BUSY); radio_job_step(&e, &q, t); assert(q.state == RIN_EMPTY); t += 200; radio_state(&e, s, t); }  /* busy: the same step again, later */
            ANSWER(LINK_IN_APPLIED); assert(q.cls == RADIO_SET_EDIT && q.code == i && q.value == e.job.value[i]);
        }
        radio_job_step(&e, &q, t); EASK("status"); HAS("\"state\":\"applied\""); assert(!e.job.on && !e.rec_state);
        assert(e.job.value[0] == (6u << 16 | radio_crc(body, 32)) && e.job.value[1] == 145350000 && e.job.value[2] == 600000 && e.job.value[3] == (0u << 28 | 1u << 26 | 3u << 22 | 12u << 16 | 18u << 8));
        assert(e.job.value[4] == 0x4d59204e && e.job.value[7] == 0x43484152 && e.job.value[8] == (2u << 16 | 1u << 8 | 5));
        memset(all, 0, 4); all[3] = 6; for (i = 1; i < 9; i++) radio_put32(all + 4 * i, e.job.value[i]); assert(e.job.value[9] == radio_crc(all, 36));
        EASK(cmd); HAS("changed");                                                                      /* read it again first */
        #define READ() do { EASK("channel 6"); ANSWER(LINK_IN_APPLIED); radio_record(&e, body, 32, t); } while (0)
        READ(); EASK(cmd); ANSWER(LINK_IN_APPLIED); ANSWER(LINK_IN_REFUSED); radio_job_step(&e, &q, t); EASK("status"); HAS("\"state\":\"refused\"");
        /* The last step. A MAIN that can tell: refused wrote nothing, unverified did. An older one cannot, so neither can we. */
        #define LAST(res) do { t += 3000; radio_state(&e, s, t); READ(); EASK(cmd); HAS("\"ok\":1"); for (i = 0; i < 9; i++) ANSWER(LINK_IN_APPLIED); ANSWER(res); radio_job_step(&e, &q, t); assert(!e.job.on); EASK("status"); } while (0)
        s[LINK_STATE_FLAGS] = LINK_STATE_EDIT_SURE; radio_state(&e, s, t);
        LAST(LINK_IN_REFUSED); HAS("\"state\":\"refused\""); HAS("\"result\":\"refused\""); assert(e.rec_state == 2);
        LAST(LINK_IN_UNVERIFIED); HAS("\"state\":\"unverified\""); HAS("\"result\":\"unverified\""); assert(!e.rec_state);
        i = q.id; radio_job_step(&e, &q, t + 5000); assert(q.id == i && q.state == RIN_EMPTY); EASK(cmd); HAS("changed");    /* not again by itself, nor unread */
        s[LINK_STATE_FLAGS] = 0; radio_state(&e, s, t);
        LAST(LINK_IN_REFUSED); HAS("\"state\":\"unverified\""); assert(!e.rec_state);
        LAST(LINK_IN_UNAUTHORIZED); HAS("\"state\":\"remote_off\"");
        t += 3000; radio_state(&e, s, t); READ(); EASK(cmd); for (i = 0; i < 9; i++) ANSWER(LINK_IN_APPLIED);
        radio_job_step(&e, &q, t); t += RIN_TTL_MS; radio_state(&e, s, t); radio_job_step(&e, &q, t); EASK("status"); HAS("no_answer"); assert(!e.rec_state);
        t += 3000; radio_state(&e, s, t); READ(); EASK(cmd); radio_job_step(&e, &q, t); t += RIN_TTL_MS; radio_state(&e, s, t); radio_job_step(&e, &q, t); EASK("status"); HAS("no_answer");
        snprintf(cmd, sizeof cmd, "clear 6 %s", tag); EASK(cmd); ANSWER(LINK_IN_APPLIED); ANSWER(LINK_IN_APPLIED); assert(q.code == RADIO_EDIT_CLEAR && q.value == radio_crc(all, 4));
        radio_job_step(&e, &q, t); EASK("status"); HAS("\"state\":\"applied\"");
        memset(body + 4, 0, 28); body[2] = 0x1f; body[3] = 0xff; body[4] = 1; READ(); EASK("channel 6"); HAS("\"empty\":1,\"memory\":\"\"}");
        at = strstr(out, "etag\":\""); memcpy(tag, at + 7, 4); snprintf(cmd, sizeof cmd, "clear 6 %s", tag); EASK(cmd); HAS("refused");
        snprintf(cmd, sizeof cmd, "write 6 %s 146520000 fm off 600000 off - - off ", tag); EASK(cmd); HAS("\"ok\":1"); assert(e.job.value[3] == (8u << 16 | 8u << 8) && e.job.value[4] == 0x20202020 && e.job.value[8] == 0xffff);
        e.job.on = 0; memset(&q, 0, sizeof q); t += 5000; radio_state(&e, s, t); EASK("channel 9"); ANSWER(LINK_IN_REFUSED); EASK("channel 9"); HAS("old_firmware");
        assert(radio_is_request((const uint8_t *)"write 6 ", 8) && radio_is_request((const uint8_t *)"channel 6", 9));
    }
    puts("radio api: ok");
}
