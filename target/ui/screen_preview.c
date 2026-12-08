/* Host fixture for the dedicated APRS screen. Touch coordinates use the head API. */
#include "aprs_screen.h"
#include <stdio.h>
#include <string.h>

static const char *const palette[] = {
    "#0c121b", "#182535", "#14202d", "#263e51",
    "#f1f7fb", "#a2b5c3", "#70e4bd", "#ff927d"
};

static void rect(void *ctx, unsigned x, unsigned y, unsigned w, unsigned h, unsigned color)
{
    (void)ctx;
    printf("<div style=\"position:absolute;left:%upx;top:%upx;width:%upx;height:%upx;background:%s\"></div>\n",
           x, y, w, h, palette[color]);
}

static void text(void *ctx, unsigned x, unsigned y, unsigned color, const char *s)
{
    (void)ctx;
    printf("<span style=\"position:absolute;left:%upx;top:%upx;color:%s\">", x, y, palette[color]);
    for (; *s; ++s) {
        if (*s == '<') fputs("&lt;", stdout);
        else if (*s == '>') fputs("&gt;", stdout);
        else if (*s == '&') fputs("&amp;", stdout);
        else putchar(*s);
    }
    puts("</span>");
}

static void stock(void *ctx)
{
    text(ctx, 8, 8, SCREEN_TEXT, "Stock display");
}

int main(int argc, char **argv)
{
    struct aprs_heard heard = {0};
    struct aprs_view_input input = {.now_ms = 400000, .gps_valid = 1, .rx_valid = 1, .rx_state = 1};
    struct aprs_view status = {.state = VIEW_OFF};
    struct aprs_screen_state state = {0};
    struct aprs_screen_page main_page, head_page;
    const struct aprs_screen_draw canvas = {rect, text, stock, NULL};
    uint8_t payload[APRS_SCREEN_WIRE_SIZE];
    uint32_t revision = 1;
    int arg = 1, binary = argc > 1 && !strcmp(argv[1], "--wire");
    unsigned i;
    if (binary) ++arg;
    heard.count = 8;
    for (i = 0; i < heard.count; ++i) {
        struct aprs_heard_entry *entry = &heard.entries[i];
        strcpy(entry->call, "N0DEMO-1");
        entry->call[7] = (char)('1' + i);
        strcpy(entry->packet, "Demo position packet");
        entry->packets = (uint16_t)(8u - i);
        entry->time_ms = input.now_ms - 12000u * i;
    }
    aprs_screen_snapshot(&main_page, &state, &heard, &input, &status, revision);
    for (; arg < argc; ++arg) {
        unsigned x, y;
        struct aprs_screen_event event;
        if (!strcmp(argv[arg], "down")) { x = 290; y = 89; }
        else if (!strcmp(argv[arg], "up")) { x = 290; y = 52; }
        else if (!strcmp(argv[arg], "station")) { x = 32; y = 45; }
        else if (!strcmp(argv[arg], "back")) { x = 12; y = 113; }
        else {
            fprintf(stderr, "usage: %s [--wire] [up|down|station|back ...]\n", argv[0]);
            return 2;
        }
        if (!aprs_screen_encode(&main_page, payload) ||
            !aprs_screen_decode(&head_page, payload, sizeof payload)) return 1;
        event = aprs_screen_touch(&head_page, x, y);
        if (aprs_screen_step(&state, &main_page, &event, &heard) == APRS_SCREEN_CHANGED)
            aprs_screen_snapshot(&main_page, &state, &heard, &input, &status, ++revision);
    }
    if (!aprs_screen_encode(&main_page, payload)) return 1;
    if (binary) return fwrite(payload, 1, sizeof payload, stdout) != sizeof payload;
    puts("<!doctype html><meta charset=utf-8><title>APRS bench preview</title>");
    puts("<div style=\"position:relative;width:320px;height:128px;overflow:hidden;"
         "font:12px monospace;margin:30px;transform:scale(2);transform-origin:top left\">");
    if (!aprs_screen_dispatch(APRS_SCREEN_CLASS, payload, sizeof payload, &canvas, &head_page)) return 1;
    puts("</div>");
    return 0;
}
