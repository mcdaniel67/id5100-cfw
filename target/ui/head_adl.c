/* Head (CONTROLLER) executor for the APRS draw list. Stock paints first, so a
 * missing or invalid record leaves the stock screen untouched. MAIN owns all
 * layout; this file only validates and draws. Format: aprs_adl.h. */
#include "aprs_adl.h"
#include "panel_layout.h"

#define BLOCK ((const uint8_t *)0x20001850u)
#define STOCK_HOME ((void (*)(void))0x08038A79u)
#define STOCK_PAGE ((void (*)(void))0x0803E9E9u)
#define FILL ((void (*)(unsigned, unsigned, unsigned, unsigned, unsigned))0x0802F853u)
#define CLEAR ((void (*)(unsigned, unsigned, unsigned, unsigned))0x0802FC8Du)
#define PIXELS ((void (*)(unsigned, unsigned, unsigned))0x0802EF33u)

struct stock_rect { uint16_t x; uint8_t y, reserved; uint16_t width; uint8_t height, padding; };
struct stock_text { uint8_t font, reserved[3]; const uint8_t *data; uint8_t length, alignment, flags, padding; };
#define TEXT ((void (*)(const struct stock_rect *, const struct stock_text *, unsigned))0x08040741u)

_Static_assert(sizeof(struct stock_rect) == 8, "stock head rectangle layout");
_Static_assert(sizeof(struct stock_text) == 12, "stock head text layout");

static void text(unsigned x, unsigned y, unsigned width, unsigned style,
                 const uint8_t *data, unsigned length)
{
    struct stock_rect box;
    if (x >= 320u || y >= 128u) return;
    /* Stock aligns inside x..x+width without checking the screen edge. */
    if (width > 320u - x) width = 320u - x;
    box = (struct stock_rect){(uint16_t)x, (uint8_t)y, 0, (uint16_t)width, 0, 0};
    struct stock_text run = {(uint8_t)ADL_FONT(style), {0}, data, (uint8_t)length,
                             (uint8_t)ADL_ALIGN(style), 0, 0};
    while (length && data[length - 1] == ' ') run.length = (uint8_t)--length;
    if (length) TEXT(&box, &run, style >> 7);
}

static void circle(unsigned cx, unsigned cy, int r)
{
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        PIXELS(cx + x, cy + y, 1); PIXELS(cx - x, cy + y, 1);
        PIXELS(cx + x, cy - y, 1); PIXELS(cx - x, cy - y, 1);
        PIXELS(cx + y, cy + x, 1); PIXELS(cx - y, cy + x, 1);
        PIXELS(cx + y, cy - x, 1); PIXELS(cx - y, cy - x, 1);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

static void run(unsigned screen)
{
    const uint8_t *r = BLOCK + ADL_OFFSET, *op, *end;
    unsigned length = r[5];
    if (r[0] != ADL_MAGIC0 || r[1] != ADL_MAGIC1 || r[2] != ADL_VERSION || r[3] != screen ||
        length > ADL_MAX_OPS || (r[6] | r[7] << 8) != adl_crc(r, length)) return;
    for (op = r + ADL_HEADER, end = op + length; op < end;) {
        unsigned kind, x, y, left = (unsigned)(end - op);
        if (left < ADL_CIRCLE_BYTES) return;   /* the shortest operation */
        kind = op[0]; x = op[1] | op[2] << 8; y = op[3];
        if (kind >= ADL_CLEAR && kind <= ADL_XOR) {
            if (left < ADL_RECT_BYTES) return;
            unsigned w = op[4] | op[5] << 8, h = op[6];
            if (kind == ADL_CLEAR) CLEAR(x, y, w, h);
            else FILL(x, y, w, h, kind == ADL_XOR);
            op += ADL_RECT_BYTES;
        } else if (kind == ADL_TEXT) {
            if (left < ADL_TEXT_BYTES || op[7] > ADL_TEXT_MAX || left < ADL_TEXT_BYTES + op[7]) return;
            text(x, y, op[4] | op[5] << 8, op[6], op + ADL_TEXT_BYTES, op[7]);
            op += ADL_TEXT_BYTES + op[7];
        } else if (kind == ADL_ROW) {
            if (left < ADL_ROW_BYTES || op[5] >= ADL_PAGE_ROWS || op[6] >= ADL_PAGE_COLS) return;
            text(x, y, 320u - x, op[4],
                 BLOCK + ADL_PAGE_OFFSET + 9u + op[5] * ADL_PAGE_COLS + op[6], ADL_PAGE_COLS - op[6]);
            op += ADL_ROW_BYTES;
        } else if (kind == ADL_CIRCLE) {
            if (left < ADL_CIRCLE_BYTES || op[4] > 63u) return;
            circle(x, y, op[4]);
            op += ADL_CIRCLE_BYTES;
        } else {
            return;
        }
    }
}

void adl_home_paint(void)
{
    STOCK_HOME();
    if (BLOCK[0x68] & 0x40u) run(ADL_SCREEN_HOME);
}

void adl_panel_paint(void)
{
    STOCK_PAGE();
    if (ui_panel_kind(BLOCK + ADL_PAGE_OFFSET)) run(ADL_SCREEN_PANEL);
}
