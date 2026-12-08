#include "aprs_screen.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned rects, texts, fallbacks;
static void rect(void *ctx, unsigned x, unsigned y, unsigned w, unsigned h, unsigned color)
{
    const struct aprs_screen_page *display = ctx;
    (void)color;
    assert(w && h && x + w <= APRS_SCREEN_WIDTH && y + h <= APRS_SCREEN_HEIGHT);
    assert(aprs_screen_touch(display, 12, 113).action == APRS_SCREEN_NONE);
    ++rects;
}
static void text(void *ctx, unsigned x, unsigned y, unsigned color, const char *s)
{
    (void)ctx; (void)color;
    assert(x < APRS_SCREEN_WIDTH && y < APRS_SCREEN_HEIGHT && strlen(s) <= 26);
    ++texts;
}
static void stock(void *ctx)
{
    const struct aprs_screen_page *display = ctx;
    assert(aprs_screen_touch(display, 12, 113).action == APRS_SCREEN_NONE);
    ++fallbacks;
}

int main(void)
{
    struct aprs_heard heard = {0};
    struct aprs_screen_state state = {0};
    struct aprs_screen_page panel, page;
    struct aprs_view_input input = {.gps_valid = 1, .rx_valid = 1, .rx_state = 1};
    struct aprs_view status = {.state = VIEW_ARMED};
    struct aprs_screen_event event;
    const struct aprs_screen_draw draw = {rect, text, stock, &panel};
    uint8_t wire[APRS_SCREEN_WIRE_SIZE];
    unsigned i, bit;

    heard.count = 6;
    for (i = 0; i < heard.count; ++i) {
        strcpy(heard.entries[i].call, "TEST0");
        heard.entries[i].call[4] = (char)('0' + i);
        heard.entries[i].packets = (uint16_t)(i + 1);
    }
    aprs_screen_snapshot(&page, &state, &heard, &input, &status, 0x12345678u);
    assert(aprs_screen_encode(&page, wire));
    assert(aprs_screen_dispatch(APRS_SCREEN_CLASS, wire, sizeof wire, &draw, &panel));
    assert(panel.revision == page.revision && rects >= 4 && texts >= 12);
    assert(aprs_screen_touch(&panel, 290, 52).action == APRS_SCREEN_NONE);
    assert(aprs_screen_touch(&panel, 270, 44).action == APRS_SCREEN_NONE);
    event = aprs_screen_touch(&panel, 290, 80);
    assert(aprs_screen_step(&state, &page, &event, &heard) == APRS_SCREEN_CHANGED);
    aprs_screen_snapshot(&page, &state, &heard, &input, &status, 2);
    assert(page.first == 1 && page.count == 4);
    assert(aprs_screen_step(&state, &page, &event, &heard) == APRS_SCREEN_IGNORED);
    event = aprs_screen_touch(&page, 20, 44);
    assert(event.action == APRS_SCREEN_STATION && event.row == 0);
    heard.entries[1].call[4] = 'X';
    assert(aprs_screen_step(&state, &page, &event, &heard) == APRS_SCREEN_IGNORED);
    heard.entries[1].call[4] = '1';
    assert(aprs_screen_step(&state, &page, &event, &heard) == APRS_SCREEN_CHANGED);
    strcpy(heard.entries[1].call, "OTHER");
    aprs_screen_snapshot(&page, &state, &heard, &input, &status, 3);
    assert(page.mode == APRS_SCREEN_DETAIL && !strcmp(page.rows[0].call, "TEST1"));
    event = aprs_screen_touch(&page, 12, 113);
    assert(aprs_screen_step(&state, &page, &event, &heard) == APRS_SCREEN_CHANGED);
    aprs_screen_snapshot(&page, &state, &heard, &input, &status, 4);
    assert(aprs_screen_encode(&page, wire));
    event = aprs_screen_touch(&page, 12, 113);
    assert(aprs_screen_step(&state, &page, &event, &heard) == APRS_SCREEN_EXIT);

    for (i = 0; i < sizeof wire; ++i) {
        for (bit = 0; bit < 8; ++bit) {
            wire[i] ^= (uint8_t)(1u << bit);
            assert(!aprs_screen_dispatch(APRS_SCREEN_CLASS, wire, sizeof wire, &draw, &panel));
            wire[i] ^= (uint8_t)(1u << bit);
        }
    }
    assert(fallbacks == sizeof wire * 8 && !panel.revision);
    assert(aprs_screen_touch(&panel, 12, 113).action == APRS_SCREEN_NONE);
    assert(!aprs_screen_dispatch(APRS_SCREEN_CLASS, wire, sizeof wire - 1, &draw, &panel));
    assert(!aprs_screen_dispatch(APRS_SCREEN_CLASS, NULL, sizeof wire, &draw, &panel));
    assert(!aprs_screen_dispatch(0x1D, NULL, 0, &draw, &panel));
    assert(fallbacks == sizeof wire * 8 + 3);

    heard.count = 0;
    aprs_screen_snapshot(&page, &state, &heard, &input, &status, 5);
    assert(!page.count && !page.first && aprs_screen_encode(&page, wire));
    assert(aprs_screen_dispatch(APRS_SCREEN_CLASS, wire, sizeof wire, &draw, &panel));
    assert(aprs_screen_touch(&panel, 12, 44).action == APRS_SCREEN_NONE);
    puts("dedicated APRS screen: scrolling, stable detail, stale input and stock fallback passed");
    return 0;
}
