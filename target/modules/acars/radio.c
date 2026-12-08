/* RMU1 RAM module: ACARS message page. Load with tools/dbg.py load, then run
 * tools/acars/acars_push.py to feed it. Unload or power-cycle removes it. */
#include "view.h"
#include "../../platform/module_ui.h"

struct acars_box acars_box = { ACARS_BOX_MAGIC, 0, 0, {{{0}, {0}, {0}, {0}, 0}} };
static struct acars_view view;
void page(uint8_t *, struct overlay *);
uint32_t input(uint32_t, int32_t);

__attribute__((section(".modhdr"), used))
const struct ram_ui_module header = {
    { MODULE_UI_MAGIC, MODULE_UI_ABI, (uint32_t)page, 0 },
    (uint32_t)input
};

void page(uint8_t *buf, struct overlay *overlay)
{
    struct ui_frame frame;
    (void)overlay;
    acars_view_draw(&view, &acars_box, &frame);
    ui_text_page(&frame, buf);
}

uint32_t input(uint32_t event, int32_t value)
{
    return acars_view_input(&view, &acars_box, event, value);
}
