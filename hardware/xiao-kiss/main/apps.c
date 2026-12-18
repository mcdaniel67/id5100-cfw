#include "apps.h"
#include <stdio.h>
#include <string.h>

/* Five columns, bit zero at the top. Fold lowercase for packet text. */
static const char keys[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-.:/ +>?%#=,!";
static const uint8_t glyph[][5] = {{62, 81, 73, 69, 62},
                                   {0, 66, 127, 64, 0},
                                   {98, 81, 73, 73, 70},
                                   {34, 65, 73, 73, 54},
                                   {24, 20, 18, 127, 16},
                                   {39, 69, 69, 69, 57},
                                   {62, 73, 73, 73, 48},
                                   {1, 113, 9, 5, 3},
                                   {54, 73, 73, 73, 54},
                                   {6, 73, 73, 73, 62},
                                   {126, 9, 9, 9, 126},
                                   {127, 73, 73, 73, 54},
                                   {62, 65, 65, 65, 34},
                                   {127, 65, 65, 34, 28},
                                   {127, 73, 73, 73, 65},
                                   {127, 9, 9, 9, 1},
                                   {62, 65, 73, 73, 122},
                                   {127, 8, 8, 8, 127},
                                   {0, 65, 127, 65, 0},
                                   {32, 64, 65, 63, 1},
                                   {127, 8, 20, 34, 65},
                                   {127, 64, 64, 64, 64},
                                   {127, 2, 12, 2, 127},
                                   {127, 4, 8, 16, 127},
                                   {62, 65, 65, 65, 62},
                                   {127, 9, 9, 9, 6},
                                   {62, 65, 81, 33, 94},
                                   {127, 9, 25, 41, 70},
                                   {38, 73, 73, 73, 50},
                                   {1, 1, 127, 1, 1},
                                   {63, 64, 64, 64, 63},
                                   {31, 32, 64, 32, 31},
                                   {63, 64, 56, 64, 63},
                                   {99, 20, 8, 20, 99},
                                   {3, 4, 120, 4, 3},
                                   {97, 81, 73, 69, 67},
                                   {8, 8, 8, 8, 8},
                                   {0, 96, 96, 0, 0},
                                   {0, 54, 54, 0, 0},
                                   {96, 16, 8, 4, 3},
                                   {0},
                                   {8, 8, 62, 8, 8},
                                   {0, 65, 34, 20, 8},
                                   {2, 1, 81, 9, 6},
                                   {67, 32, 16, 8, 97},
                                   {20, 127, 20, 127, 20},
                                   {20, 20, 20, 20, 20},
                                   {0, 64, 48, 0, 0},
                                   {0, 0, 95, 0, 0}};
_Static_assert(sizeof glyph / 5 == sizeof keys - 1, "font");

void app_box(canvas fb, int x, int y, int w, int h, int ink) {
    if (x >= APP_W || y >= APP_H || w <= 0 || h <= 0 || x <= -w || y <= -h)
        return;
    int right = x > APP_W - w ? APP_W : x + w, bottom = y > APP_H - h ? APP_H : y + h;
    for (int j = y < 0 ? 0 : y; j < bottom; j++)
        for (int i = x < 0 ? 0 : x; i < right; i++) {
            uint8_t *b = &fb[j / 8 * APP_W + i], mask = 1u << (j % 8);
            if (ink)
                *b |= mask;
            else
                *b &= ~mask;
        }
}

void app_text(canvas fb, int x, int y, const char *s, int scale, int ink) {
    if (scale < 1 || scale > 4 || y >= APP_H || y <= -7 * scale)
        return;
    for (; *s && x < APP_W; s++, x += 6 * scale) {
        char c = *s;
        if (c >= 'a' && c <= 'z')
            c -= 'a' - 'A';
        const char *p = strchr(keys, c);
        const uint8_t *g = glyph[(p ? p : strchr(keys, '?')) - keys];
        for (int i = 0; i < 5; i++)
            for (int j = 0; j < 7; j++)
                if (g[i] & (1 << j))
                    app_box(fb, x + i * scale, y + j * scale, scale, scale, ink);
    }
}

static void label(canvas f, int x, int y, const char *s) { app_text(f, x, y, s, 1, 1); }
static void number(canvas f, int x, int y, unsigned n, const char *unit, int size) {
    char s[32];
    snprintf(s, sizeof s, "%u%s", n, unit);
    app_text(f, x, y, s, size, 1);
}

static void sender(const struct app_packet *p, char s[12]) {
    if (p->len < 16) {
        strcpy(s, "SHORT");
        return;
    }
    unsigned n = 0;
    for (int i = 7; i < 13; i++) {
        unsigned c = p->data[i] >> 1;
        if (c == ' ')
            break;
        s[n++] = c >= 33 && c < 127 ? c : '?';
    }
    if (!n)
        s[n++] = '?';
    unsigned ssid = (p->data[13] >> 1) & 15;
    if (ssid)
        n += snprintf(s + n, 12 - n, "-%u", ssid);
    s[n] = 0;
}

static void packet_body(canvas f, const struct app_packet *p) {
    unsigned limit = p->len < sizeof p->data ? p->len : sizeof p->data;
    for (unsigned i = 13; i + 2 < limit && i < 70; i += 7) {
        if (!(p->data[i] & 1))
            continue;
        if (p->data[i + 1] != 3 || p->data[i + 2] != 240)
            break;
        char line[49];
        for (unsigned pos = i + 3, y = 67; pos < limit; pos += 48, y += 15) {
            unsigned n = limit - pos < 48 ? limit - pos : 48;
            for (unsigned j = 0; j < n; j++) {
                unsigned c = p->data[pos + j];
                line[j] = c >= 32 && c <= 126 ? c : '.';
            }
            line[n] = 0;
            label(f, 10, y, line);
        }
        if (p->len > limit)
            label(f, 10, 99, "PREVIEW TRUNCATED");
        return;
    }
    label(f, 10, 70, "NO AX.25 UI TEXT");
}

static void packets(canvas f, struct app_state *s, const struct app_feed *d, unsigned e) {
    if (!d->count) {
        label(f, 75, 59, "WAITING FOR APRS PACKETS");
        return;
    }
    if (!s->detail && e == SELECT)
        /* Use the displayed row even if a packet arrived during the tap. */
        s->detail = s->newest ? s->newest - s->cursor : d->rows[s->cursor % d->count].seq;
    if (s->detail) {
        for (unsigned i = 0; i < d->count; i++)
            if (d->rows[i].seq == s->detail) {
                const struct app_packet *p = &d->rows[i];
                char name[12];
                sender(p, name);
                app_text(f, 10, 31, name, 3, 1);
                number(f, 218, 32, p->len, " BYTES", 1);
                number(f, 218, 45, (d->now - p->at) / 1000, " SEC AGO", 1);
                packet_body(f, p);
                return;
            }
        label(f, 30, 60, "PACKET EXPIRED / BACK TO LIST");
        return;
    }
    s->newest = d->rows[0].seq;
    s->cursor %= d->count;
    if (e == NEXT)
        s->cursor = (s->cursor + 1) % d->count;
    if (e == PREV)
        s->cursor = (s->cursor + d->count - 1) % d->count;

    for (unsigned i = s->cursor / 4 * 4; i < d->count && i < s->cursor / 4 * 4 + 4; i++) {
        const struct app_packet *p = &d->rows[i];
        char name[12], line[48];
        int y = 22 + (i % 4) * 22, on = i == s->cursor;
        sender(p, name);
        snprintf(line, sizeof line, "%uB  %uS AGO", (unsigned)p->len,
                 (unsigned)((d->now - p->at) / 1000));
        if (on)
            app_box(f, 2, y + 2, 5, 16, 1);
        app_text(f, 10, y + 3, name, 2, 1);
        app_text(f, 160, y + 7, line, 1, 1);
    }
}

static void traffic(canvas f, struct app_state *s, const struct app_feed *d, unsigned e) {
    s->cursor %= APP_BINS;
    if (e == NEXT)
        s->cursor = (s->cursor + 1) % APP_BINS;
    if (e == PREV)
        s->cursor = (s->cursor + APP_BINS - 1) % APP_BINS;
    unsigned peak = 1;
    for (unsigned i = 0; i < APP_BINS; i++)
        if (d->bins[i] > peak)
            peak = d->bins[i];
    number(f, 10, 24, s->cursor, " MIN AGO", 1);
    number(f, 105, 24, d->bins[s->cursor], " FRAMES", 1);
    label(f, 218, 24, "LAST 128 RX");
    for (unsigned i = 0; i < APP_BINS; i++) {
        int x = 300 - i * 10, h = 54 * d->bins[i] / peak;
        app_box(f, x, 99 - h, 8, h, 1);
        app_box(f, x, 101, 8, i == s->cursor ? 6 : 1, 1);
    }
}

static void link_info(canvas f, struct app_state *s, const struct app_feed *d, unsigned e) {
    (void)s;
    (void)e;
    label(f, 10, 30, "SERIAL BAUD");
    number(f, 10, 44, d->baud, "", 2);
    label(f, 170, 30, "BLE KISS");
    app_text(f, 170, 44, d->ble ? "ATTACHED" : "IDLE", 2, 1);
    label(f, 10, 73, "FRAMES RECEIVED");
    number(f, 10, 86, d->total, "", 2);
    if (d->stats_seen) {
        number(f, 170, 73, d->stats_age / 1000, " SEC SINCE STATS", 1);
        number(f, 170, 86, d->lost, " LOST", 1);
    } else
        label(f, 170, 80, "NO LINK STATS");
}

static unsigned packet_tap(struct app_state *s, const struct app_feed *d, unsigned x, unsigned y) {
    (void)x;
    if (!s->detail && y >= 22 && y < 110) {
        unsigned row = (s->cursor % APP_ROWS) / 4 * 4 + (y - 22) / 22;
        if (row < d->count && row < s->newest) {
            s->cursor = row;
            return SELECT;
        }
    }
    return TICK;
}

static unsigned traffic_tap(struct app_state *s, const struct app_feed *d, unsigned x, unsigned y) {
    (void)d;
    (void)y;
    if (x >= 10 && x < 310)
        s->cursor = 29 - (x - 10) / 10;
    return TICK;
}

/* Stopwatch state is local to the viewer. cursor holds the elapsed time
 * while paused and the start timestamp while running. Unsigned subtraction
 * also works across the millisecond counter wrap. */
static void watch(canvas f, struct app_state *s, const struct app_feed *d, unsigned e) {
    if (e == PREV)
        s->cursor = s->detail = 0;
    if (e == SELECT) {
        s->cursor = d->now - s->cursor;
        s->detail = !s->detail;
    }
    unsigned sec = (s->detail ? d->now - s->cursor : s->cursor) / 1000;
    char buf[24];
    snprintf(buf, sizeof buf, "%02u:%02u:%02u", sec / 3600, sec / 60 % 60, sec % 60);
    app_text(f, 160 - 12 * (int)strlen(buf), 41, buf, 4, 1);
    label(f, 140, 84, s->detail ? "RUNNING" : "PAUSED");
}
static unsigned watch_tap(struct app_state *s, const struct app_feed *d, unsigned x, unsigned y) {
    (void)s;
    (void)d;
    (void)x;
    (void)y;
    return SELECT;
}

static const struct application apps[] = {{"PACKETS", {"PREV", "OPEN", "NEXT"}, packets, packet_tap, 1},
                                          {"TRAFFIC", {"NEWER", "", "OLDER"}, traffic, traffic_tap, 0},
                                          {"LINK", {"", "", ""}, link_info, NULL, 0},
                                          {"TIMER", {"RESET", "TOGGLE", ""}, watch, watch_tap, 0}};
enum { COUNT = sizeof apps / sizeof apps[0] };

void app_frame(canvas f, struct app_state *s, const struct app_feed *d, unsigned e, unsigned x,
               unsigned y) {
    memset(f, 0, APP_BYTES);
    if (s->app > COUNT || e == HOME)
        *s = (struct app_state){0};
    if (e == TAP) {
        e = TICK;
        if (x < 320 && y < 128) {
            if (y < 20 && s->app)
                e = BACK;
            else if (y >= 112)
                e = (unsigned[]){PREV, SELECT, NEXT, BACK}[x / 80];
            else if (!s->app && y >= 24 && y < 106) {
                unsigned id = (s->cursor % COUNT) / 4 * 4 + x / 80;
                if (id < COUNT) {
                    s->cursor = id;
                    e = SELECT;
                }
            } else if (s->app && apps[s->app - 1].tap)
                e = apps[s->app - 1].tap(s, d, x, y);
        }
    }
    if (e == BACK) {
        if (s->app && apps[s->app - 1].nested && s->detail)
            s->detail = 0;
        else if (s->app)
            *s = (struct app_state){0, s->app - 1, 0, 0};
        e = TICK;
    }
    if (!s->app) {
        s->cursor %= COUNT;
        if (e == NEXT)
            s->cursor = (s->cursor + 1) % COUNT;
        if (e == PREV)
            s->cursor = (s->cursor + COUNT - 1) % COUNT;
        if (e == SELECT) {
            *s = (struct app_state){s->cursor + 1, 0, 0, 0};
            e = TICK;
        }
    }
    app_box(f, 0, 3, 320, 17, 1);
    app_text(f, 7, 8, s->app ? apps[s->app - 1].name : "ID-5100 / APPS", 1, 0);
    app_text(f, 239, 8, s->app ? "BACK" : "XIAO / RX", 1, 0);
    if (s->app)
        apps[s->app - 1].update(f, s, d, e);
    else
        for (unsigned i = s->cursor / 4 * 4; i < COUNT && i < s->cursor / 4 * 4 + 4; i++) {
            int w = 80, x0 = (i % 4) * w + 3, on = s->cursor == i;
            /* A vertical byte spans eight rows. Keep the focus change
             * inside one page so even wraparound fits one FBZ reply. */
            if (on)
                app_box(f, x0 + 5, 96, w - 16, 6, 1);
            if (i == 3) {
                app_box(f, x0 + 21, 40, 32, 32, 1);
                app_box(f, x0 + 24, 43, 26, 26, 0);
                app_box(f, x0 + 36, 46, 3, 12, 1);
                app_box(f, x0 + 36, 55, 10, 3, 1);
                app_box(f, x0 + 33, 35, 8, 4, 1);
            } else
                for (int j = 0; j < 4; j++) {
                    int h = i == 0 ? 4 : i == 1 ? (int[]){12, 24, 16, 32}[j] : 8 + j * 8;
                    app_box(f, x0 + 17 + j * (i ? 11 : 0), i ? 72 - h : 40 + 8 * j,
                            i ? 8 : 40 - j * 4, h, 1);
                }
            app_text(f, x0 + (w - 6 - (int)strlen(apps[i].name) * 6) / 2, 80, apps[i].name, 1, 1);
        }
    const char *buttons[] = {"PREV", "OPEN", "NEXT", "BACK"};
    if (s->app)
        for (unsigned i = 0; i < 3; i++)
            buttons[i] = apps[s->app - 1].buttons[i];
    for (int i = 0; i < 4; i++) {
        app_box(f, i * 80, 110, 79, 15, 1);
        app_text(f, i * 80 + 40 - 3 * (int)strlen(buttons[i]), 114, buttons[i], 1, 0);
    }
}
