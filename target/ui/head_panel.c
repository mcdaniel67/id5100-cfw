/* A stock class-1D paint callback for MAIN's reusable format-9 layouts. */
#include "panel_layout.h"
#include "aprs_head_draw.h"
#include "aprs_screen.h"

#define PUBLISHED_PAGE ((const uint8_t *)0x200018d8u)
#define STOCK_PAINT ((void (*)(void))0x0803e9e9u)
#define CONTENT_WIDTH 283u /* Stock Version rail starts at x=283. */

static const uint8_t *line(const uint8_t *page, unsigned row)
{
    return page + PANEL_HEADER + row * PANEL_COLS;
}

static int printable(const uint8_t *page)
{
    for (unsigned row = 0; row < 7; ++row) {
        if (row == 1) continue;
        for (unsigned i = 0; i < PANEL_COLS; ++i) {
            unsigned c = line(page, row)[i];
            if (c < 32 || c > 126) return 0;
        }
    }
    return 1;
}

static void draw_line(const uint8_t *page, unsigned row, unsigned x, unsigned y, unsigned skip)
{
    const uint8_t *text = line(page, row) + skip;
    char label[PANEL_COLS + 1];
    unsigned length = PANEL_COLS - skip;
    while (length && text[length - 1] == ' ') --length;
    for (unsigned i = 0; i < length; ++i) label[i] = (char)text[i];
    label[length] = 0;
    aprs_head_text(0, x, y, SCREEN_TEXT, label);
}

void aprs_panel_paint(void)
{
    const uint8_t *page = PUBLISHED_PAGE;
    unsigned kind = ui_panel_kind(page);
    unsigned action = page[5] & PANEL_ACTION_MASK;
    /* Keep the stock framing and its real Up, Down and Back hit areas. */
    STOCK_PAINT();
    if (!kind || !printable(page)) return;
    aprs_head_rect(0, 0, 0, CONTENT_WIDTH, 128, SCREEN_BG);
    /* Format-9 carries the Version page count, which does not track our lists. */
    aprs_head_rect(0, CONTENT_WIDTH, 0, 320 - CONTENT_WIDTH, 14, SCREEN_BG);
    draw_line(page, 0, 8, 4, 0);
    aprs_head_rect(0, 4, 18, CONTENT_WIDTH - 8, 1, SCREEN_LINE);

    for (unsigned i = 0; i < 4; ++i) {
        unsigned y = 25 + 19 * i;
        unsigned selected = kind == PANEL_LIST && line(page, i + 2)[0] == '>';
        if (kind == PANEL_LIST)
            aprs_head_rect(0, 4, y - 2, CONTENT_WIDTH - 8, 17, selected ? SCREEN_HEADER : SCREEN_ROW);
        if (kind == PANEL_EDITOR && i == 0)
            aprs_head_rect(0, 4, y - 2, CONTENT_WIDTH - 8, 17, SCREEN_ROW);
        if (kind == PANEL_EDITOR && i == 1) y -= 5; /* Cursor belongs with its field. */
        draw_line(page, i + 2, kind == PANEL_DETAIL ? 12 : 8, y,
                  kind == PANEL_LIST && (selected || line(page, i + 2)[0] == ' ') ? 2 : 0);
    }

    aprs_head_rect(0, 4, 106, 214, 1, SCREEN_LINE);
    draw_line(page, 6, 8, 112, 0);
    if (action) {
        aprs_head_rect(0, 225, 99, 54, 26, SCREEN_HEADER);
        aprs_head_text(0, 233, 106, SCREEN_TEXT,
                       action == PANEL_MENU ? "Menu" : action == PANEL_APPLY ? "Apply" : "OK");
    }
}
