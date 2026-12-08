/* Reusable text layouts. Stock transport and input decoding are outside this API. */
#ifndef ID5100_UI_LAYOUT_H
#define ID5100_UI_LAYOUT_H
#include "../platform/plat.h"
#include "panel_layout.h"

#define UI_BODY_ROWS 4u
#define UI_LIST_VISIBLE 4u

struct ui_frame { char rows[PAGE_LINES][PAGE_COLS]; uint8_t kind; };

struct ui_list_position { unsigned selected, first; };

void ui_dashboard(struct ui_frame *, const char *title, const char *const rows[UI_BODY_ROWS],
                  const char *help);
void ui_detail(struct ui_frame *, const char *title, const char *const rows[UI_BODY_ROWS],
               const char *help);
void ui_list_move(struct ui_list_position *, unsigned count, int delta);
void ui_list(struct ui_frame *, const char *title, const char *const *items,
             unsigned count, const struct ui_list_position *);
void ui_editor(struct ui_frame *, const char *title, const char *label,
               const char *value, const char *help);
void ui_text_page(const struct ui_frame *, uint8_t *page);

#endif
