#pragma once
#include <stdint.h>

/* No radio handles or platform dependencies. Browser and host simulator own
 * one navigation state per display. Pixels use the head's vertical pages. */
enum { APP_W = 320, APP_H = 128, APP_BYTES = 5120, APP_ROWS = 12, APP_BINS = 30 };
enum app_event { TICK, PREV, NEXT, SELECT, BACK, HOME, TAP };
struct app_state {
    uint32_t app, cursor, detail, newest;
};
struct app_packet {
    uint32_t seq, at;
    uint16_t len;
    uint8_t data[96];
};
struct app_feed {
    uint32_t now, total, baud, lost, stats_age;
    unsigned stats_seen, ble, count;
    struct app_packet rows[APP_ROWS]; /* newest first */
    uint8_t bins[APP_BINS];           /* age in minutes, up to 128 samples total */
};
typedef uint8_t *canvas;
void app_box(canvas, int x, int y, int w, int h, int ink);
void app_text(canvas, int x, int y, const char *, int scale, int ink);
void app_frame(canvas, struct app_state *, const struct app_feed *, unsigned event, unsigned x,
               unsigned y);

struct application {
    const char *name;
    const char *buttons[3]; /* PREV, SELECT, NEXT. BACK belongs to the shell. */
    void (*update)(canvas, struct app_state *, const struct app_feed *, unsigned event);
    unsigned (*tap)(struct app_state *, const struct app_feed *, unsigned x, unsigned y);
    unsigned nested; /* BACK clears detail before leaving */
};
