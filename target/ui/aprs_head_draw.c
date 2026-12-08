/* Stock E8 head drawing adapter. The caller owns the paint task and frame. */
#include "aprs_head_draw.h"
#include "aprs_screen.h"
#include <stddef.h>

#define FRAMEBUFFER ((const volatile uint8_t *)0x20000008u)
#define CLEAR_RECT ((void (*)(unsigned, unsigned, unsigned, unsigned))0x0802fc8du)
#define FILL_RECT ((void (*)(unsigned, unsigned, unsigned, unsigned, unsigned))0x0802f853u)

struct stock_rect {
    uint16_t x;
    uint8_t y, reserved;
    uint16_t width;
    uint8_t height, padding;
};

struct stock_text {
    uint8_t font, reserved[3];
    const char *data;
    uint8_t length, alignment, flags, padding;
};

_Static_assert(sizeof(struct stock_rect) == 8 && offsetof(struct stock_rect, width) == 4,
               "stock head rectangle layout");
_Static_assert(offsetof(struct stock_text, data) == 4 && offsetof(struct stock_text, length) == 8,
               "stock head text layout");

#define DRAW_TEXT ((void (*)(const struct stock_rect *, const struct stock_text *, unsigned))0x08040741u)

void aprs_head_rect(void *ctx, unsigned x, unsigned y, unsigned width, unsigned height, unsigned color)
{
    (void)ctx;
    if (x >= APRS_SCREEN_WIDTH || y >= APRS_SCREEN_HEIGHT || !width || !height) return;
    if (width > APRS_SCREEN_WIDTH - x) width = APRS_SCREEN_WIDTH - x;
    if (height > APRS_SCREEN_HEIGHT - y) height = APRS_SCREEN_HEIGHT - y;

    if (color == SCREEN_HEADER || color == SCREEN_LINE) {
        FILL_RECT(x, y, width, height, 0);
    } else {
        CLEAR_RECT(x, y, width, height);
        if (color == SCREEN_ROW) FILL_RECT(x, y + height - 1, width, 1, 0);
    }
}

void aprs_head_text(void *ctx, unsigned x, unsigned y, unsigned color, const char *label)
{
    struct stock_rect box;
    struct stock_text text = {.font = 12, .data = label};
    unsigned inverted;
    (void)ctx;
    (void)color;
    if (x >= APRS_SCREEN_WIDTH || y > APRS_SCREEN_HEIGHT - 12u) return;
    while (text.length < 26u && label[text.length]) ++text.length;
    if (!text.length) return;
    box = (struct stock_rect){.x = (uint16_t)x, .y = (uint8_t)y,
                              .width = (uint16_t)(APRS_SCREEN_WIDTH - x), .height = 12};
    inverted = (FRAMEBUFFER[(y / 8u) * APRS_SCREEN_WIDTH + x] >> (y % 8u)) & 1u;
    DRAW_TEXT(&box, &text, inverted);
}
