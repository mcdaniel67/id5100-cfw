#ifndef ID5100_UI_DEMO_H
#define ID5100_UI_DEMO_H
#include "../../ui/layout.h"

struct ui_demo {
    struct ui_list_position list;
    uint32_t passes;
    uint8_t view, brightness, draft, status_read;
};

#define UI_DEMO_INITIAL { {0, 0}, 0, 0, 5, 5, 0 }
uint32_t ui_demo_input(struct ui_demo *, uint32_t event, int32_t value);
void ui_demo_draw(const struct ui_demo *, struct ui_frame *);
#endif
