/* Exercise both real parsers, the RAM tick, the companion renderer and the
 * stock-first sender. Optional trace for the head firmware simulation. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define MODULE_HOST_TEST
#define LINK_DUPLEX
#define LINK_APPS
#include "../../target/modules/aprsrx/afsk.h"
static uint8_t registers[0x90000];
static uint32_t words[0x90000 / 4];
static struct afsk_frame fake_slots[AFSK_SLOTS];
#include "../../target/modules/link0/link0.c"

static struct parser rx;
static struct app_feed feed_data = {.baud = 9600, .total = 26};
static uint8_t wire[APP_WIRE], screen[APP_BYTES];
static unsigned n, at, ax, drop, commits;
static FILE *trace;

void host_tx(uint8_t byte) {
    unsigned len = feed(&rx, byte);
    if (!len)
        return;
    if (rx.data[0] == LINK_T_AX25) {
        assert(len == 41 && !memcmp(rx.data + 1, fake_slots[0].data, 40));
        ax++;
        return;
    }
    assert(rx.data[0] == APP_LINK && at == n);
    if (drop)
        return;
    at = 0;
    n = app_reply(wire, rx.data, len, &feed_data);
    assert(n && n <= sizeof wire);
}

void host_display(unsigned offset, const uint8_t *b, unsigned len) {
    assert(APP_MARK == FBZ_MARK && !(APP_DIRTY & 1) && !(R(0x1207a) & 0xf3));
    unsigned pos = offset - FBZ_LINK;
    if (trace) {
        fputc(offset >> 8, trace);
        fputc(offset, trace);
        fputc(len, trace);
        assert(fwrite(b, 1, len, trace) == len);
    }
    for (unsigned i = 0; i < len;) {
        unsigned t = b[i++];
        if (t < 128)
            pos += t + 1;
        else if (t < 192) {
            memcpy(screen + pos, b + i, t - 127);
            pos += t - 127;
            i += t - 127;
        } else {
            memset(screen + pos, b[i++], t - 191);
            pos += t - 191;
        }
    }
    if (pos == APP_BYTES)
        commits++;
}

#ifdef LINK_FAST
void host_tdr(uint8_t b) { host_tx(b); }
static void host_dtc_kick(void) { assert(0); }
#endif

static void step(void) {
    SSR = 0x84;
    if (at < n && k.passes % 4 == 0) {
        R(0x88265) = wire[at++];
        SSR |= 64;
    }
    tick();
}
static void setup(void) {
    memset(&app_panel, 0, sizeof app_panel);
    memset(&k, 0, sizeof k);
    memset(&peer, 0, sizeof peer);
    memset(&input, 0, sizeof input);
    memset(&rx, 0, sizeof rx);
    memset(registers, 0, sizeof registers);
    memset(words, 0, sizeof words);
    memset(screen, 0xa5, sizeof screen);
    n = at = drop = commits = 0;
    MSTP = STOP;
    L(0x1b700) = 0x41525831;
    R(0x1b705) = 1;
    L(0x1b724) = 0x1eb7c;
    L(APRS_UI_ADDR) = APRS_UI_MAGIC;
    L(BEACON_STATUS_ADDR) = BEACON_STATUS_MAGIC;
    R(BEACON_STATUS_ADDR + 53) = BEACON_STATUS_TIMED_REV;
    memcpy(registers + 0x12038, "130000", 6);
    R(0x13984) = 0x56;
    R(0xce9) = 0x1d;
}
static void expect(struct app_state s) {
    unsigned goal = commits + 1;
    for (unsigned i = 0; i < 18000 && commits < goal; i++) {
        step();
        APP_DIRTY = 0;
    }
    uint8_t expected[APP_BYTES];
    app_frame(expected, &s, &feed_data, TICK, 0, 0);
    assert(commits == goal && !memcmp(screen, expected, sizeof screen));
    if (trace) {
        fputc(0, trace);
        fputc(0, trace);
        fputc(0, trace);
        assert(fwrite(screen, 1, sizeof screen, trace) == sizeof screen);
    }
}
static void press(unsigned code) {
    R(0x12046) = 0x1d;
    R(0x12047) = code;
    for (unsigned i = 0; i < 8; i++)
        step();
    assert(R(0x12047) == code);
    R(0x12046) = R(0x12047) = 0;
    step();
}
static void launch(void) {
    step();
    assert(!APP_MARK && app_panel.state == APP_WAIT);
    press(4);
    assert(app_panel.state == APP_RUNNING);
}
int main(int argc, char **argv) {
    setup();
    if (argc == 2) {
        trace = fopen(argv[1], "wb");
        assert(trace);
    }
    R(0x12039) = '2';
    step();
    assert(!k.n);
    R(0x12039) = '3';
    L(BEACON_STATUS_ADDR + 8) = 1;
    step();
    assert(!k.n);
    L(BEACON_STATUS_ADDR + 8) = 0;
    R(APRS_UI_ADDR + offsetof(struct aprs_ui_state, owned)) = 1;
    step();
    assert(!k.n);
    R(APRS_UI_ADDR + offsetof(struct aprs_ui_state, owned)) = 0;
    k.passes = 90000;
    launch();
    R(0x1207a) = 2;
    for (unsigned i = 0; i < 1000 && !app_panel.len; i++)
        step();
    assert(app_panel.len && !APP_MARK);
    R(0x1207a) = 0;
    step();
    assert(APP_MARK == FBZ_MARK && APP_DIRTY);
    APP_MARK = 0;
    BLK(0x340) = 'A';
    BLK(0x341) = 'D';
    BLK(0x345) = 248;
    app_page(NULL, NULL);
    assert(!APP_MARK);
    BLK(0x345) = 199;
    APP_MARK = 1;
    app_page(NULL, NULL);
    assert(APP_MARK == 1);
    APP_MARK = 0;
    app_page(NULL, NULL);
    assert(APP_MARK == FBZ_MARK);
    fake_slots[0].len = 40;
    fake_slots[0].data[4] = END;
    L(0x1b728) = 1;
    for (unsigned i = 0; i < 100; i++)
        step();
    assert(!app_panel.sent && ax == 1);
    expect((struct app_state){0});
    printf("launcher %u passes / %u fragments\n", (unsigned)k.passes, (unsigned)app_panel.sent);
    press(7);
    expect((struct app_state){.cursor = 1});
    press(4);
    expect((struct app_state){.app = 2});
    press(6);
    expect((struct app_state){.app = 2, .cursor = 29});
    if (trace) {
        fclose(trace);
        trace = NULL;
    }
    for (unsigned i = 0; i < 3000; i++)
        step();
    assert(commits == 4 && app_panel.state == APP_RUNNING);
    press(12);
    expect((struct app_state){.cursor = 1});
    /* A menu step, including wraparound, must finish in one reply. */
    for (unsigned i = 0; i < 8; i++) {
        unsigned before = app_panel.sent;
        press(i < 4 ? 7 : 6);
        expect((struct app_state){.cursor = (i < 4 ? i + 2 : 8 - i) % 4});
        assert(app_panel.sent == before + 1);
    }
    R(0x13984) = 0;
    step();
    assert(!APP_MARK && APP_DIRTY && app_panel.state == APP_STOPPED);
    setup();
    launch();
    expect((struct app_state){0});
    drop = 1;
    for (unsigned i = 0; i < 3000; i++)
        step();
    assert(!APP_MARK && app_panel.state == APP_WAIT && APP_DIRTY);
    drop = 0;
    launch();
    expect((struct app_state){0});
    setup();
    launch();
    expect((struct app_state){0});
    R(0x12422) = 128;
    step();
    assert(!APP_MARK && app_panel.state == APP_STOPPED);
    setup();
    launch();
    uint8_t bad[] = {APP_LINK, APP_REPLY, 0, 0, 0, 3, 0, 0, 0x80, 0};
    panel_receive(bad, sizeof bad);
    assert(!app_panel.len);
    assert(!panel_end((uint8_t[]){0}, 1, 0));
    assert(!panel_end((uint8_t[]){253}, 1, 0));
    assert(!panel_end((uint8_t[]){128}, 1, 0));
    assert(!panel_end((uint8_t[]){252, 0}, 2, 5100));
    assert(!panel_end((uint8_t[]){252, 0, 252, 0, 252, 0, 252, 0, 252, 0, 252, 0, 252, 0}, 14, 0));
    puts(
        "app link: exact screens, delta, idle, stock priority, AX.25, guards, exit and timeout passed");
}
