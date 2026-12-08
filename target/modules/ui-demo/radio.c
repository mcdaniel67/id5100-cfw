#include "demo.h"
#include "../../platform/module_ui.h"

static struct ui_demo demo = UI_DEMO_INITIAL;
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
    ui_demo_draw(&demo, &frame);
    ui_text_page(&frame, buf);
#ifdef UI_DEMO_INFO_TITLE
    /* Version's text painter obtains its label from this little-endian index.
     * Use the stock INFORMATION label only on the expected Version header. */
    if (buf[0] == 9u && buf[1] == 85u && buf[2] == 0u)
        buf[1] = 84u;
#endif
}

uint32_t input(uint32_t event, int32_t value)
{
    return ui_demo_input(&demo, event, value);
}
