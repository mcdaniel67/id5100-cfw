/* Synthetic normal-bank order, exercised through the editor controls. */
#include "aprs_editor.h"
#include "f_codec.h"
#include "../platform/plat.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct aprs_editor editor;
static struct aprs_preferences prefs;
static uint8_t page[PAGE_BYTES], expected[F_LAYOUT_SLOTS];

static void press(unsigned key)
{
    assert(aprs_editor_key(&editor, key, &prefs) == EDITOR_NONE);
    aprs_editor_render(&editor, &prefs, 0, 0, page);
}

static void dial(int delta)
{
    aprs_editor_dial(&editor, 0, delta, &prefs);
    aprs_editor_render(&editor, &prefs, 0, 0, page);
}

static void enter(unsigned field)
{
    editor.page = EDITOR_SETTINGS;
    editor.selected = field;
    press(EDITOR_QUICK);
    assert(editor.field == field && editor.page == EDITOR_VALUE);
}

static void check_order(void)
{
    uint8_t actual[F_LAYOUT_SLOTS];
    assert(f_unpack(actual, editor.layout));
    assert(!memcmp(actual, expected, sizeof expected));
    assert(editor.home_key == (f_layout_dest(expected, 14) + 1) % F_LAYOUT_SLOTS);
}

static void select_pair(int first, int second)
{
    enter(FIELD_LAYOUT);
    dial(first);
    assert(editor.cursor == first);
    press(EDITOR_QUICK);
    dial(second - first);
    assert(editor.cursor == second);
}

static void check_pair(int first, int second)
{
    select_pair(first, second);
    press(EDITOR_BACK);
    assert(editor.cursor == first && editor.page == EDITOR_VALUE);
    press(EDITOR_BACK);
    assert(editor.selected == FIELD_LAYOUT && editor.page == EDITOR_SETTINGS);
    check_order();

    select_pair(first, second);
    press(EDITOR_QUICK);
    if (first == second) {
        assert(editor.page == EDITOR_VALUE);
        press(EDITOR_BACK);
        press(EDITOR_BACK);
    } else {
        assert(editor.selected == FIELD_SAVE && editor.page == EDITOR_SETTINGS);
        uint8_t temp = expected[first];
        expected[first] = expected[second];
        expected[second] = temp;
    }
    check_order();
}

int main(void)
{
    aprs_editor_init(&editor);
    f_layout_reset(expected);
    assert(f_layout_swap(expected, 2, 14));
    assert(f_pack(editor.layout, expected));
    editor.home_key = 3;

    select_pair(2, 3);
    const char *from = "New F-1/3  SCAN", *to = "New F-1/4  APRS";
    assert(!memcmp(page + PAGE_HDR + 4 * PAGE_COLS, from, strlen(from)));
    assert(!memcmp(page + PAGE_HDR + 5 * PAGE_COLS, to, strlen(to)));
    press(EDITOR_BACK);
    press(EDITOR_BACK);

    /* Accumulate edits on the same draft, including moves across pages. */
    for (int first = 0; first < 15; ++first)
        for (int second = 0; second < 15; ++second)
            check_pair(first, second);

    for (int key = 0; key < 15; ++key) {
        enter(FIELD_HOME_KEY);
        dial(key - editor.home_key);
        assert(editor.cursor == key);
        press(EDITOR_QUICK);
        assert(f_layout_swap(expected, f_layout_dest(expected, 14), key ? key - 1 : 14));
        check_order();
    }

    enter(FIELD_LAYOUT);
    dial(-1);
    assert(editor.cursor == F_LAYOUT_SLOTS);
    press(EDITOR_QUICK);
    f_layout_reset(expected);
    check_order();
    assert(editor.selected == FIELD_SAVE && editor.page == EDITOR_SETTINGS);
    puts("Layout picker: all pairs, BACK, cumulative edits, APRS moves and restore passed");
    return 0;
}
