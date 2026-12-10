#ifndef ID5100_PANEL_LAYOUT_H
#define ID5100_PANEL_LAYOUT_H

#include <stdint.h>
#include "aprs_head_title.h"

/* UIKit v1 over the stock format-9 page. Rows 0 and 6 are title and help.
 * Rows 2–5 are content. The resident transport owns row 1. */
enum ui_panel_kind { PANEL_STOCK, PANEL_DASHBOARD, PANEL_LIST, PANEL_DETAIL, PANEL_EDITOR };
enum ui_panel_action { PANEL_NO_ACTION = 0, PANEL_SELECT = 8, PANEL_MENU = 16, PANEL_APPLY = 24 };
#define PANEL_KIND_BASE 0xa0u
#define PANEL_ACTION_MASK 0x18u
#define PANEL_CONFIRM_KEY 0x0cu
#define PANEL_HEADER 9u
#define PANEL_COLS 26u
#define PANEL_FONT 12u
#define PANEL_CONTENT_WIDTH 283u /* the stock Version rail starts here */

static inline unsigned ui_panel_kind(const uint8_t *page)
{
    unsigned kind = (unsigned)(page[5] & ~PANEL_ACTION_MASK) - PANEL_KIND_BASE;
    if (page[0] != 9 || (page[1] != 85 && page[1] != 84) || page[2] ||
        page[6] != APRS_HEAD_TITLE_TAG_LO || page[7] != APRS_HEAD_TITLE_TAG_HI ||
        !kind || kind > PANEL_EDITOR) return PANEL_STOCK;
    return kind;
}

static inline unsigned ui_panel_action(const uint8_t *page)
{
    return ui_panel_kind(page) ? page[5] & PANEL_ACTION_MASK : PANEL_NO_ACTION;
}

static inline void ui_panel_mark(uint8_t *page, unsigned kind)
{
    if (page[0] != 9 || (page[1] != 85 && page[1] != 84) || page[2] ||
        !kind || kind > PANEL_EDITOR) return;
    page[5] = (uint8_t)(PANEL_KIND_BASE + kind);
    page[6] = APRS_HEAD_TITLE_TAG_LO;
    page[7] = APRS_HEAD_TITLE_TAG_HI;
}

#endif
