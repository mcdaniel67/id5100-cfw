/* Simulator-only Cortex-M3 adapter. No firmware patch or device access. */
#include "../../target/ui/aprs_screen.h"
#ifdef APRS_HEAD_RASTER
#include "../../target/ui/aprs_head_draw.h"
#endif
#include <stddef.h>

struct text_op {
    uint16_t x, y;
    char text[27];
};

struct aprs_probe_trace {
    uint32_t rectangles, texts, fallback;
    struct text_op ops[32];
};

struct aprs_probe_trace trace;
static struct aprs_screen_page displayed;
#define VISIBLE ((const uint8_t *)0x20001850u)

void *memcpy(void *dest, const void *src, size_t n)
{
    unsigned char *to = dest;
    const unsigned char *from = src;
    while (n--) *to++ = *from++;
    return dest;
}

void *memset(void *dest, int value, size_t n)
{
    unsigned char *to = dest;
    while (n--) *to++ = (unsigned char)value;
    return dest;
}

static void rect(void *ctx, unsigned x, unsigned y, unsigned w, unsigned h, unsigned color)
{
    (void)ctx; (void)x; (void)y; (void)w; (void)h; (void)color;
    ++trace.rectangles;
#ifdef APRS_HEAD_RASTER
    aprs_head_rect(ctx, x, y, w, h, color);
#endif
}

static void text(void *ctx, unsigned x, unsigned y, unsigned color, const char *label)
{
    struct text_op *op;
    unsigned i;
    (void)ctx; (void)color;
    if (trace.texts >= sizeof trace.ops / sizeof trace.ops[0]) return;
    op = &trace.ops[trace.texts++];
    op->x = (uint16_t)x;
    op->y = (uint16_t)y;
    for (i = 0; i + 1u < sizeof op->text && label[i]; ++i) op->text[i] = label[i];
    op->text[i] = 0;
#ifdef APRS_HEAD_RASTER
    aprs_head_text(ctx, x, y, color, label);
#endif
}

static void stock(void *ctx)
{
    (void)ctx;
    ++trace.fallback;
}

uint32_t probe_paint(unsigned screen_class, const uint8_t *wire, unsigned length)
{
    const struct aprs_screen_draw draw = {rect, text, stock, NULL};
    trace.rectangles = trace.texts = trace.fallback = 0;
    return (uint32_t)aprs_screen_dispatch(screen_class, wire, length, &draw, &displayed);
}

void probe_page(void)
{
    probe_paint(VISIBLE[0x55], VISIBLE + APRS_SCREEN_OFFSET, APRS_SCREEN_WIRE_SIZE);
}

uint32_t probe_tap(unsigned x, unsigned y)
{
    if (VISIBLE[0x55] != APRS_SCREEN_CLASS) return 0;
    struct aprs_screen_event event = aprs_screen_touch(&displayed, x, y);
    return event.action | (uint32_t)event.row << 8;
}
