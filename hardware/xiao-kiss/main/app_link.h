#pragma once
#include "apps.h"
#include "frames.h"

/* Bench-only display transport. Poll: type, kind, challenge[4], requested
 * position BE16, event. Reply: type, kind, same challenge, start BE16,
 * FBZ tokens. Empty tokens at position zero acknowledge an unchanged screen. */
enum {
    APP_LINK = 0x0e,
    APP_POLL = 1,
    APP_REPLY = 2,
    APP_RESET = 255,
    APP_HEADER = 8,
    APP_TOKENS = 128,
    APP_WIRE = 2 * (APP_HEADER + APP_TOKENS + 2) + 2
};
unsigned app_reply(uint8_t *wire, const uint8_t *request, unsigned len, const struct app_feed *feed);
