/* Version-page view of the in-radio ACARS experiment, plus the message store. */
#include "acarsrx.h"
#include "../../ui/layout.h"

struct acarsrx_msg acarsrx_msgs[ACARSRX_MSGS];

static void copy(char *dst, unsigned size, const char *src)
{
    unsigned i = 0;
    for (; i + 1u < size && src[i]; ++i) dst[i] = src[i];
    dst[i] = '\0';
}

void acarsrx_sink(void *ctx, const struct acars_msg *m)
{
    struct acarsrx_msg *slot = &acarsrx_msgs[acarsrx.messages % ACARSRX_MSGS];
    (void)ctx;
    copy(slot->flight, sizeof slot->flight, m->flight);
    copy(slot->reg, sizeof slot->reg, m->reg[0] == '.' ? m->reg + 1 : m->reg);
    copy(slot->label, sizeof slot->label, m->label);
    copy(slot->text, sizeof slot->text, m->text);
    ++acarsrx.messages;
}

static char *put(char *at, char *end, const char *s)
{
    while (*s && at < end) *at++ = *s++;
    return at;
}
static char *num(char *at, char *end, uint32_t n)
{
    char r[10];
    unsigned k = 0;
    do { r[k++] = (char)('0' + n % 10u); n /= 10u; } while (n);
    while (k && at < end) *at++ = r[--k];
    return at;
}

void acarsrx_draw(struct ui_frame *frame)
{
    static char line[4][PAGE_COLS];
    static const char *const why[] = {
        "Receiving AN11 9600/s", "Paused: transmitting", "Yield: APRS receiver",
        "Paused: DTC in use", "Stopped: lost resource", "Stopped by host"
    };
    const char *rows[UI_BODY_ROWS];
    char *a, *e;
    unsigned i;
    for (i = 0; i < 4u; ++i) line[i][0] = '\0';

    a = line[0]; e = line[0] + PAGE_COLS - 2u;
    a = put(a, e, "Lvl "); a = num(a, e, acarsrx.lvl_mean);
    a = put(a, e, " dev "); a = num(a, e, acarsrx.lvl_dev);
    a = put(a, e, " gap "); a = num(a, e, acarsrx.gaps); *a = '\0';
    rows[0] = line[0];
    rows[1] = acarsrx.reason < sizeof why / sizeof why[0] ? why[acarsrx.reason] : "?";
    if (acarsrx.messages) {
        const struct acarsrx_msg *m = &acarsrx_msgs[(acarsrx.messages - 1u) % ACARSRX_MSGS];
        a = line[1]; e = line[1] + PAGE_COLS - 2u;
        if (m->flight[0]) { a = put(a, e, m->flight); a = put(a, e, " "); }
        a = put(a, e, m->reg); a = put(a, e, " "); a = put(a, e, m->label); *a = '\0';
        rows[2] = line[1];
        rows[3] = m->text;
    } else {
        a = line[1]; e = line[1] + PAGE_COLS - 2u;
        a = put(a, e, "No frames, "); a = num(a, e, acarsrx.rejected); a = put(a, e, " rej"); *a = '\0';
        rows[2] = line[1];
        rows[3] = "Tune band A to ACARS (AM)";
    }
    a = line[2]; e = line[2] + PAGE_COLS - 1u;
    a = put(a, e, "Frames "); a = num(a, e, acarsrx.messages);
    a = put(a, e, "  rej "); a = num(a, e, acarsrx.rejected); *a = '\0';
    ui_dashboard(frame, "ACARS in-radio (test)", rows, line[2]);
}

#ifndef ACARSRX_HOST_TEST
#include "../../platform/plat.h"
void page(uint8_t *buf, struct overlay *overlay);
__attribute__((section(".modhdr"), used))
const struct ram_module header = { MOD_MAGIC, 1u, (uint32_t)page, (uint32_t)tick };

void page(uint8_t *buf, struct overlay *overlay)
{
    struct ui_frame frame;
    (void)overlay;
    acarsrx_draw(&frame);
    ui_text_page(&frame, buf);
}
#endif
