/* Radio API (main/radio_api.h): requests, replies and refusals, no radio. */
#include <assert.h>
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
    ask("dial a 1", 0); HAS("remote_off"); assert(r.state == RIN_EMPTY);

    radio_state(&v, s, 1000);
    ask("status\n", 1100);
    HAS("\"remote\":1"); HAS("\"main\":\"b\""); HAS("\"aprs\":{\"on\":1,\"side\":\"a\",\"beacon\":0}");
    HAS("\"a\":{\"hz\":144390000,\"mode\":\"vfo\",\"name\":\"\",\"memory\":\"\",\"channel\":null,\"busy\":0,\"signal_raw\":496}");
    HAS("\"b\":{\"hz\":442625000,\"mode\":\"memory\",\"name\":\"WB7\\\"DOB\\\\       ?\",\"memory\":\"A73\",\"channel\":89,\"busy\":1");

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
    puts("radio api: ok");
}
