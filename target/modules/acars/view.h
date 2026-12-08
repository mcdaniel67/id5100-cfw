/* ACARS RAM page: the head shows messages that a host decoder writes into
 * acars_box over the debug link (tools/acars/acars_push.py). Layout is a
 * versioned contract with that tool; multi-byte fields are big-endian on MAIN.
 *
 * Writer protocol: message number m (1, 2, ...) goes to slot (m-1) % SLOTS.
 * The tool first zeroes that slot's `tag` (hiding the older message it is
 * about to overwrite), writes the fields, writes `tag` = m, then `total` = m.
 * The page shows an entry only when its tag matches the number it expects
 * there, so a half-written entry is never displayed. */
#ifndef ID5100_ACARS_VIEW_H
#define ID5100_ACARS_VIEW_H
#include "../../ui/layout.h"

#define ACARS_BOX_MAGIC 0x41435631u   /* "ACV1" */
#define ACARS_SLOTS 8u

struct acars_entry {                  /* 96 bytes */
    char flight[8], reg[8], label[4];
    char text[72];
    uint32_t tag;
};

struct acars_box {                    /* 12 + 8 * 96 = 780 bytes */
    uint32_t magic;
    uint32_t total;
    uint32_t feed;                    /* bumped by the tool while it runs */
    struct acars_entry entry[ACARS_SLOTS];
};

struct acars_view {
    struct ui_list_position list;
    uint32_t open_tag;
    uint8_t view;
};

uint32_t acars_view_input(struct acars_view *, const struct acars_box *, uint32_t event, int32_t value);
void acars_view_draw(const struct acars_view *, const struct acars_box *, struct ui_frame *);
#endif
