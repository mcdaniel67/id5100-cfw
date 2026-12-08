#include "view.h"
#include "../../platform/module_ui.h"

enum { DASHBOARD, LIST, DETAIL };

/* Newest first: index 0 is message `total`. Returns 0 if not (yet) valid. */
static const struct acars_entry *nth(const struct acars_box *box, unsigned index)
{
    uint32_t number;
    const struct acars_entry *e;
    if (box->magic != ACARS_BOX_MAGIC || index >= ACARS_SLOTS || index >= box->total) return 0;
    number = box->total - index;
    e = &box->entry[(number - 1u) % ACARS_SLOTS];
    return e->tag == number ? e : 0;
}

static unsigned count(const struct acars_box *box)
{
    unsigned n = 0;
    while (n < ACARS_SLOTS && nth(box, n)) ++n;
    return n;
}

static const struct acars_entry *by_tag(const struct acars_box *box, uint32_t tag)
{
    const struct acars_entry *e;
    if (!tag || box->magic != ACARS_BOX_MAGIC) return 0;
    e = &box->entry[(tag - 1u) % ACARS_SLOTS];
    return e->tag == tag ? e : 0;
}

/* Bounded copy of a field that may lack its NUL; skips the address dot. */
static unsigned put(char *out, unsigned at, unsigned room, const char *in, unsigned max)
{
    unsigned i = 0;
    if (max && in[0] == '.') { ++in; --max; }
    for (; i < max && in[i] && at < room; ++i) out[at++] = in[i];
    return at;
}

/* "AA0123 N123AB H1" (flight omitted on uplinks), always NUL terminated. */
static void line(char *out, unsigned size, const struct acars_entry *e)
{
    unsigned room = size - 1u, at = 0;
    if (e->flight[0]) {
        at = put(out, at, room, e->flight, sizeof e->flight);
        if (at < room) out[at++] = ' ';
    }
    at = put(out, at, room, e->reg, sizeof e->reg);
    if (at < room) out[at++] = ' ';
    at = put(out, at, room, e->label, sizeof e->label);
    out[at] = '\0';
}

static void number(char *out, uint32_t n)
{
    char reverse[10];
    unsigned size = 0;
    do { reverse[size++] = (char)('0' + n % 10u); n /= 10u; } while (n);
    while (size) *out++ = reverse[--size];
    *out = '\0';
}

uint32_t acars_view_input(struct acars_view *v, const struct acars_box *box, uint32_t event, int32_t value)
{
    unsigned n = count(box);
    if (event == MODULE_UI_BACK) {
        if (v->view == DETAIL) v->view = LIST;
        else if (v->view == LIST) v->view = DASHBOARD;
        else return MODULE_UI_PASS;
        return MODULE_UI_CONSUMED;
    }
    if (event == MODULE_UI_SELECT) {
        if (v->view == DASHBOARD) v->view = LIST;
        else if (v->view == LIST && v->list.selected < n) {
            v->open_tag = box->total - v->list.selected;
            v->view = DETAIL;
        }
        return MODULE_UI_CONSUMED;
    }
    if ((event == MODULE_UI_PREVIOUS || event == MODULE_UI_NEXT) && value > 0) {
        int step = value > 8 ? 8 : (int)value;
        if (v->view == LIST) ui_list_move(&v->list, n, event == MODULE_UI_PREVIOUS ? -step : step);
        return MODULE_UI_CONSUMED;
    }
    return MODULE_UI_PASS;
}

void acars_view_draw(const struct acars_view *v, const struct acars_box *box, struct ui_frame *frame)
{
    static char items[ACARS_SLOTS][PAGE_COLS - 1u];
    static char text[3][PAGE_COLS];
    static char total[24];
    const char *list[ACARS_SLOTS];
    const char *rows[UI_BODY_ROWS] = {0, 0, 0, 0};
    unsigned i, n = count(box);

    for (i = 0; i < n; ++i) { line(items[i], sizeof items[i], nth(box, i)); list[i] = items[i]; }
    if (v->view == LIST) {
        struct ui_list_position p = v->list;
        ui_list_move(&p, n, 0);                        /* clamp if the list shrank */
        ui_list(frame, "ACARS messages", list, n, &p);
        return;
    }
    if (v->view == DETAIL) {
        const struct acars_entry *e = by_tag(box, v->open_tag);
        if (!e) {
            rows[0] = "Message replaced";
            rows[1] = "by newer traffic";
            ui_detail(frame, "ACARS", rows, "BACK Return");
            return;
        }
        line(items[0], sizeof items[0], e);
        rows[0] = items[0];
        {   /* message text wrapped over three 24-column rows */
            unsigned at = 0, k;
            for (i = 0; i < 3u; ++i) {
                for (k = 0; k < PAGE_COLS - 2u && at < sizeof e->text && e->text[at]; ++k, ++at)
                    text[i][k] = e->text[at];
                text[i][k] = '\0';
                rows[i + 1u] = text[i];
            }
        }
        ui_detail(frame, e->flight[0] ? "Flight message" : "Ground message", rows, "BACK Return");
        return;
    }
    total[0] = '\0';
    if (box->magic == ACARS_BOX_MAGIC) {
        const char *label = "Messages ";
        unsigned at = 0;
        while (*label) total[at++] = *label++;
        number(total + at, box->total);
    }
    rows[0] = box->magic == ACARS_BOX_MAGIC ? total : "Module not ready";
    rows[1] = n ? (line(items[0], sizeof items[0], nth(box, 0)), items[0]) : "Waiting for traffic";
    rows[2] = "Decoder: laptop feed";
    ui_dashboard(frame, "ACARS airband", rows, "QUICK List    BACK Exit");
}
