#ifndef ID5100_APRS_SCREEN_H
#define ID5100_APRS_SCREEN_H

#include "aprs_editor.h"
#include "aprs_view.h"

/* Proposed class and versioned payload inside the MAIN-to-head display block. */
#define APRS_SCREEN_CLASS 0x27u
#define APRS_SCREEN_OFFSET 0x88u
#define APRS_SCREEN_ROWS 4u
#define APRS_SCREEN_WIRE_SIZE 101u
#define APRS_SCREEN_WIDTH 320u
#define APRS_SCREEN_HEIGHT 128u

enum aprs_screen_mode { APRS_SCREEN_LIST, APRS_SCREEN_DETAIL };
enum aprs_screen_action { APRS_SCREEN_NONE, APRS_SCREEN_BACK, APRS_SCREEN_UP,
                          APRS_SCREEN_DOWN, APRS_SCREEN_STATION };
enum aprs_screen_result { APRS_SCREEN_IGNORED, APRS_SCREEN_CHANGED, APRS_SCREEN_EXIT };
enum aprs_screen_color { SCREEN_BG, SCREEN_HEADER, SCREEN_ROW, SCREEN_LINE,
                         SCREEN_TEXT, SCREEN_MUTED, SCREEN_ACCENT, SCREEN_ALERT };

struct aprs_screen_row {
    char call[APRS_VIEW_CALL];
    uint16_t age, packets;
};

struct aprs_screen_page {
    uint32_t revision; /* MAIN changes this whenever an actionable snapshot changes */
    uint8_t mode, status, gps, rx, first, total, count;
    struct aprs_screen_row rows[APRS_SCREEN_ROWS];
    char packet[27];
};

struct aprs_screen_state {
    uint8_t first, detail_open;
    struct aprs_heard_entry detail;
};

struct aprs_screen_event {
    uint32_t revision;
    uint8_t action, row;
};

struct aprs_screen_draw {
    void (*rect)(void *, unsigned x, unsigned y, unsigned w, unsigned h, unsigned color);
    void (*text)(void *, unsigned x, unsigned y, unsigned color, const char *text);
    void (*stock)(void *);
    void *context;
};

void aprs_screen_snapshot(struct aprs_screen_page *, const struct aprs_screen_state *,
                          const struct aprs_heard *, const struct aprs_view_input *,
                          const struct aprs_view *, uint32_t revision);
unsigned aprs_screen_step(struct aprs_screen_state *, const struct aprs_screen_page *,
                          const struct aprs_screen_event *, const struct aprs_heard *);
int aprs_screen_encode(const struct aprs_screen_page *, uint8_t wire[APRS_SCREEN_WIRE_SIZE]);
int aprs_screen_decode(struct aprs_screen_page *, const uint8_t *, unsigned size);
/* The adapter owns serialization of display and input across tasks. */
int aprs_screen_dispatch(unsigned screen_class, const uint8_t *, unsigned size,
                         const struct aprs_screen_draw *, struct aprs_screen_page *display);
struct aprs_screen_event aprs_screen_touch(const struct aprs_screen_page *, unsigned x, unsigned y);

#endif
