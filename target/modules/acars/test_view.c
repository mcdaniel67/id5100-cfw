/* Host test for the ACARS page model: built with layout.c under ASan/UBSan. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "view.h"
#include "../../platform/module_ui.h"

static struct acars_box box;

static void set(char *dst, unsigned size, const char *src) { memset(dst, 0, size); memcpy(dst, src, strlen(src) < size ? strlen(src) : size); }

static void add(const char *flight, const char *reg, const char *label, const char *text)
{
    uint32_t m = box.total + 1u;
    struct acars_entry *e = &box.entry[(m - 1u) % ACARS_SLOTS];
    set(e->flight, sizeof e->flight, flight);
    set(e->reg, sizeof e->reg, reg);
    set(e->label, sizeof e->label, label);
    set(e->text, sizeof e->text, text);
    e->tag = m;
    box.total = m;
}

static int row_has(const struct ui_frame *f, unsigned row, const char *s)
{
    char line[PAGE_COLS + 1];
    memcpy(line, f->rows[row], PAGE_COLS); line[PAGE_COLS] = '\0';
    return strstr(line, s) != 0;
}

int main(void)
{
    struct acars_view v;
    struct ui_frame f;
    unsigned i;
    memset(&v, 0, sizeof v);
    memset(&box, 0, sizeof box);

    acars_view_draw(&v, &box, &f);
    assert(row_has(&f, 2, "Module not ready"));
    box.magic = ACARS_BOX_MAGIC;
    acars_view_draw(&v, &box, &f);
    assert(row_has(&f, 3, "Waiting for traffic"));

    add("AA0123", ".N123AB", "H1", "POS N47.6 W122.3 FL350 then a long tail that wraps over three rows of the detail page ok");
    add("", ".N987ZX", "_d", "");
    acars_view_draw(&v, &box, &f);
    assert(row_has(&f, 2, "Messages 2") && row_has(&f, 3, "N987ZX _d"));

    assert(acars_view_input(&v, &box, MODULE_UI_SELECT, 0) == MODULE_UI_CONSUMED);
    acars_view_draw(&v, &box, &f);
    assert(row_has(&f, 2, "N987ZX _d") && row_has(&f, 3, "AA0123 N123AB H1"));
    acars_view_input(&v, &box, MODULE_UI_NEXT, 1);
    acars_view_input(&v, &box, MODULE_UI_SELECT, 0);
    acars_view_draw(&v, &box, &f);
    assert(row_has(&f, 0, "Flight message") && row_has(&f, 2, "AA0123 N123AB H1"));
    assert(row_has(&f, 3, "POS N47.6") && row_has(&f, 4, "hen a long"));
    assert(row_has(&f, 5, "ps over three rows of th"));   /* 72-char field, 3 x 24 */

    /* Overwritten by newer traffic while open: says so, does not show the wrong message. */
    for (i = 0; i < ACARS_SLOTS; ++i) add("UA0001", ".N1", "Q0", "x");
    acars_view_draw(&v, &box, &f);
    assert(row_has(&f, 2, "Message replaced"));

    /* The slot being overwritten has its tag cleared first: the list shows
     * the seven intact messages and never the half-written one. */
    assert(acars_view_input(&v, &box, MODULE_UI_BACK, 0) == MODULE_UI_CONSUMED);
    box.entry[box.total % ACARS_SLOTS].tag = 0;            /* oldest shown slot */
    memcpy(box.entry[box.total % ACARS_SLOTS].reg, ".TORN", 6);
    acars_view_draw(&v, &box, &f);
    for (i = 2; i < 6; ++i) assert(!row_has(&f, i, "TORN"));
    v.list.selected = 7; v.list.first = 4;                 /* scroll to the end */
    acars_view_draw(&v, &box, &f);
    for (i = 2; i < 6; ++i) assert(!row_has(&f, i, "TORN"));
    assert(row_has(&f, 5, "UA0001"));                      /* clamped to 7 items */

    /* Fields with no terminator stay inside the frame. */
    memset(&box.entry[0], 'Z', sizeof box.entry[0] - sizeof box.entry[0].tag);
    for (i = 0; i < 1000; ++i) {
        acars_view_input(&v, &box, i & 1 ? MODULE_UI_NEXT : MODULE_UI_SELECT, 3);
        acars_view_draw(&v, &box, &f);
        if (v.view == 2 && (i % 7) == 0) acars_view_input(&v, &box, MODULE_UI_BACK, 0);
    }
    v.view = 0;
    assert(acars_view_input(&v, &box, MODULE_UI_BACK, 0) == MODULE_UI_PASS);
    puts("acars page: empty/not-ready, newest-first list, detail wrap, replaced message, torn entry, unterminated fields passed");
    return 0;
}
