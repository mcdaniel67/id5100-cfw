#include "main/apps.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Feed for the host preview and transport drill. No live radio inputs. */
void preview(uint8_t *fb, struct app_state *s, unsigned k, unsigned x, unsigned y, uint32_t now) {
    struct app_feed d = {
        .baud = 153600, .ble = 1, .stats_seen = 1, .stats_age = 800, .now = now, .count = 12};
    for (unsigned i = 0; i < APP_BINS; i++) {
        d.bins[i] = (i * i + 5 * i + 3) % 8;
        d.total += d.bins[i];
    }
    for (unsigned i = 0; i < APP_ROWS; i++) {
        struct app_packet *p = &d.rows[i];
        p->seq = d.total - i;
        p->at = 0u - 12000u * i;
        const char *payload =
            i % 2 ? ">FIELD STATION / BATTERY 12.8V" : "!1234.56N/00123.45E>TRAIL CHECKPOINT";
        p->len = 16 + strlen(payload);
        for (int j = 0; j < 6; j++) {
            p->data[j] = "AP5100"[j] << 1;
            p->data[7 + j] = "TEST  "[j] << 1;
        }
        p->data[6] = 0x60;
        p->data[13] = 0x61 | (i + 1) << 1;
        p->data[14] = 3;
        p->data[15] = 240;
        memcpy(p->data + 16, payload, strlen(payload));
    }
    app_frame(fb, s, &d, k, x, y);
}

#ifndef APP_PREVIEW
int main(void) {
    uint8_t fb[APP_BYTES], old[APP_BYTES];
    struct app_state s = {0};
    struct app_feed d = {0};
    preview(fb, &s, TICK, 0, 0, 0);
    memcpy(old, fb, sizeof fb);
    preview(fb, &s, TAP, 10, 50, 0);
    assert(s.app == 1 && !s.detail && memcmp(old, fb, sizeof fb));
    preview(fb, &s, TAP, 13, 52, 0);
    assert(s.detail && s.cursor == 1);
    app_frame(fb, &s, &d, TICK, 0, 0);
    struct app_state list = {1, 0, 0, 42};
    d.count = 2;
    d.rows[0].seq = 43;
    d.rows[1].seq = 42;
    app_frame(fb, &list, &d, TAP, 10, 30);
    assert(list.detail == 42);
    preview(fb, &s, BACK, 0, 0, 0);
    assert(s.app == 1 && !s.detail);
    preview(fb, &s, BACK, 0, 0, 0);
    assert(!s.app && !memcmp(old, fb, sizeof fb));
    preview(fb, &s, TAP, 99, 52, 0);
    preview(fb, &s, TAP, 10, 60, 0);
    assert(s.app == 2 && s.cursor == 29);
    preview(fb, &s, NEXT, 0, 0, 0);
    assert(!s.cursor);
    preview(fb, &s, HOME, 0, 0, 0);
    preview(fb, &s, PREV, 0, 0, 0);
    preview(fb, &s, SELECT, 0, 0, 0);
    assert(s.app == 4);
    preview(fb, &s, SELECT, 0, 0, UINT32_MAX - 499);
    preview(fb, &s, SELECT, 0, 0, 500);
    assert(!s.detail && s.cursor == 1000);
    preview(fb, &s, PREV, 0, 0, 501);
    assert(!s.cursor);
    for (unsigned i = 0; i < 256; i++) {
        s = (struct app_state){1, UINT32_MAX, 42, 0};
        d.count = 1;
        d.rows[0].seq = 42;
        d.rows[0].len = i;
        memset(d.rows[0].data, i, sizeof d.rows[0].data);
        app_frame(fb, &s, &d, TICK, 0, 0);
        s = (struct app_state){i, UINT32_MAX, UINT32_MAX, 0};
        app_frame(fb, &s, &d, TAP, UINT32_MAX, UINT32_MAX);
        assert(s.app <= 4);
    }
    memset(fb, 0, sizeof fb);
    app_box(fb, -1, -1, 2, 2, 1);
    app_box(fb, 319, 127, 2, 2, 1);
    assert(fb[0] == 1 && fb[APP_BYTES - 1] == 128);
    puts("apps: launcher, packet detail, traffic, timer wrap, invalid input and clipping passed");
}
#endif
