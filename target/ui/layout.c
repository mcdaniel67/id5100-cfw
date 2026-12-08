#include "layout.h"

static void put(struct ui_frame *frame, unsigned row, unsigned col, const char *text)
{
    if (!text) return;
    for (; *text && col < PAGE_COLS; ++col, ++text) frame->rows[row][col] = *text;
}

static void start(struct ui_frame *frame, unsigned kind, const char *title, const char *help)
{
    unsigned r, c;
    frame->kind = (uint8_t)kind;
    for (r = 0; r < PAGE_LINES; ++r)
        for (c = 0; c < PAGE_COLS; ++c) frame->rows[r][c] = ' ';
    put(frame, 0, 0, title);
    put(frame, 6, 0, help);
}

void ui_dashboard(struct ui_frame *frame, const char *title,
                  const char *const rows[UI_BODY_ROWS], const char *help)
{
    unsigned i;
    start(frame, PANEL_DASHBOARD, title, help);
    for (i = 0; i < UI_BODY_ROWS; ++i) put(frame, i + 2u, 0, rows[i]);
}

void ui_detail(struct ui_frame *frame, const char *title,
               const char *const rows[UI_BODY_ROWS], const char *help)
{
    unsigned i;
    start(frame, PANEL_DETAIL, title, help);
    for (i = 0; i < UI_BODY_ROWS; ++i) put(frame, i + 2u, 1, rows[i]);
}

void ui_list_move(struct ui_list_position *position, unsigned count, int delta)
{
    unsigned target;
    if (!count) {
        position->selected = position->first = 0;
        return;
    }
    target = position->selected < count ? position->selected : count - 1u;
    if (delta < 0) {
        unsigned step = 0u - (unsigned)delta;
        target = step > target ? 0 : target - step;
    } else {
        unsigned room = count - 1u - target;
        target += (unsigned)delta > room ? room : (unsigned)delta;
    }
    position->selected = target;
    if (position->first > target) position->first = target;
    if (target - position->first >= UI_LIST_VISIBLE)
        position->first = target - UI_LIST_VISIBLE + 1u;
    if (count <= UI_LIST_VISIBLE) position->first = 0;
    else if (position->first > count - UI_LIST_VISIBLE) position->first = count - UI_LIST_VISIBLE;
}

void ui_list(struct ui_frame *frame, const char *title, const char *const *items,
             unsigned count, const struct ui_list_position *position)
{
    unsigned i;
    start(frame, PANEL_LIST, title, "QUICK Select  BACK Return");
    if (!count) put(frame, 2, 0, "No items");
    for (i = 0; i < UI_LIST_VISIBLE && position->first < count && i < count - position->first; ++i) {
        unsigned index = position->first + i;
        if (index == position->selected) put(frame, i + 2u, 0, ">");
        put(frame, i + 2u, 2, items[index]);
    }
}

void ui_editor(struct ui_frame *frame, const char *title, const char *label,
               const char *value, const char *help)
{
    start(frame, PANEL_EDITOR, title, help);
    put(frame, 2, 0, label);
    put(frame, 3, 1, value);
}

void ui_text_page(const struct ui_frame *frame, uint8_t *page)
{
    unsigned r, c;
    ui_panel_mark(page, frame->kind);
    for (r = 0; r < PAGE_LINES; ++r) {
        if (r == 1u) continue; /* resident transport marks ownership */
        for (c = 0; c < PAGE_COLS; ++c)
            page[PAGE_HDR + r * PAGE_COLS + c] = (uint8_t)frame->rows[r][c];
    }
}
