#include <stdio.h>
#include <string.h>
#include "../modules/ui-demo/demo.h"
#include "../platform/module_ui.h"

int main(int argc, char **argv)
{
    struct ui_demo demo = UI_DEMO_INITIAL;
    struct ui_frame frame;
    int wire = argc > 1 && !strcmp(argv[1], "--wire");
    unsigned i;
    for (int arg = 1 + wire; arg < argc; ++arg) {
        static const char *const keys[] = {"up", "down", "quick", "back"};
        unsigned key;
        for (key = 0; key < sizeof keys / sizeof keys[0]; ++key)
            if (!strcmp(argv[arg], keys[key])) break;
        if (key == sizeof keys / sizeof keys[0]) {
            fprintf(stderr, "usage: %s [--wire] [up|down|quick|back ...]\n", argv[0]);
            return 1;
        }
        if (ui_demo_input(&demo, MODULE_UI_PREVIOUS + key, 1) == MODULE_UI_READ_STATUS)
            ui_demo_input(&demo, MODULE_UI_STATUS, 12345);
    }
    ui_demo_draw(&demo, &frame);
    memcpy(frame.rows[1], MODULE_UI_MARKER, sizeof MODULE_UI_MARKER - 1);
    if (wire) {
        uint8_t page[PAGE_BYTES] = {9, 85, 0, 1, 1};
        memcpy(page + PAGE_HDR + PAGE_COLS, frame.rows[1], PAGE_COLS);
        ui_text_page(&frame, page);
        return fwrite(page, 1, sizeof page, stdout) != sizeof page;
    }
    for (i = 0; i < PAGE_LINES; ++i) printf("|%.*s|\n", (int)PAGE_COLS, frame.rows[i]);
    return 0;
}
