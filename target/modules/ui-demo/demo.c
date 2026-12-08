#include "demo.h"
#include "../../platform/module_ui.h"

enum { DASHBOARD, LIST, DETAIL, EDITOR };
enum { STATUS_ITEM, PREVIEW_ITEM, INPUT_ITEM, ABOUT_ITEM, BACK_ITEM };
static const char *const items[] = {
    "Service status", "Preview level", "Input", "About", "Exit to dashboard"
};

static void number(char *out, uint32_t n)
{
    char reverse[10];
    unsigned size = 0;
    do {
        reverse[size++] = (char)('0' + n % 10u);
        n /= 10u;
    } while (n);
    while (size) *out++ = reverse[--size];
    *out = '\0';
}

uint32_t ui_demo_input(struct ui_demo *demo, uint32_t event, int32_t value)
{
    if (event == MODULE_UI_STATUS) {
        demo->passes = (uint32_t)value;
        demo->status_read = 1;
        return MODULE_UI_CONSUMED;
    }
    if (event == MODULE_UI_BACK) {
        switch (demo->view) {
        case EDITOR:
        case DETAIL: demo->view = LIST; break;
        case LIST: demo->view = DASHBOARD; break;
        default: return MODULE_UI_PASS;
        }
        return MODULE_UI_CONSUMED;
    }
    if (event == MODULE_UI_SELECT) {
        switch (demo->view) {
        case DASHBOARD:
            demo->view = LIST;
            break;
        case LIST:
            if (demo->list.selected == BACK_ITEM) demo->view = DASHBOARD;
            else if (demo->list.selected == PREVIEW_ITEM) {
                demo->draft = demo->brightness;
                demo->view = EDITOR;
            } else {
                demo->view = DETAIL;
                if (demo->list.selected == STATUS_ITEM) return MODULE_UI_READ_STATUS;
            }
            break;
        case DETAIL:
            if (demo->list.selected == STATUS_ITEM) return MODULE_UI_READ_STATUS;
            break;
        case EDITOR:
            demo->brightness = demo->draft;
            demo->view = LIST;
            break;
        }
        return MODULE_UI_CONSUMED;
    }
    if ((event == MODULE_UI_PREVIOUS || event == MODULE_UI_NEXT) && value > 0) {
        int step = value > 100 ? 100 : (int)value;
        if (event == MODULE_UI_PREVIOUS) step = -step;
        if (demo->view == LIST)
            ui_list_move(&demo->list, sizeof items / sizeof items[0], step);
        if (demo->view == EDITOR) {
            int level = (int)demo->draft + step;
            demo->draft = (uint8_t)(level < 0 ? 0 : level > 9 ? 9 : level);
        }
        return MODULE_UI_CONSUMED;
    }
    return MODULE_UI_PASS;
}

void ui_demo_draw(const struct ui_demo *demo, struct ui_frame *frame)
{
    char value[11];
    const char *rows[UI_BODY_ROWS] = {0, 0, 0, 0};
    switch (demo->view) {
    case LIST:
        ui_list(frame, "Platform tools", items, sizeof items / sizeof items[0], &demo->list);
        break;
    case EDITOR:
        number(value, demo->draft);
        ui_editor(frame, "Preview level", "Dial or arrows (0-9)", value,
                  "QUICK Apply   BACK Cancel");
        break;
    case DETAIL:
        if (demo->list.selected == STATUS_ITEM) {
            number(value, demo->passes);
            rows[0] = "MAIN service passes";
            rows[1] = demo->status_read ? value : "Unavailable";
        } else if (demo->list.selected == INPUT_ITEM) {
            rows[0] = "Dial / arrows: move";
            rows[1] = "QUICK: select";
            rows[2] = "BACK: return";
        } else {
            rows[0] = "ID-5100 MAIN";
            rows[1] = "RAM UI ABI 1";
        }
        ui_detail(frame, items[demo->list.selected], rows,
                  demo->list.selected == STATUS_ITEM ? "QUICK Read    BACK Return" : "BACK Return");
        break;
    default:
        number(value, demo->brightness);
        rows[0] = "UI workshop";
        rows[1] = "Preview level";
        rows[2] = value;
        ui_dashboard(frame, "Platform dashboard", rows, "QUICK Tools   BACK Exit");
        break;
    }
}
