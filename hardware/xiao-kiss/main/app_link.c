#include "app_link.h"
#include <string.h>
#include "../../../target/ui/fbz.h"

_Static_assert(FBZ_FRAME == APP_TOKENS && FBZ_BYTES == APP_BYTES, "app wire geometry");

/* A single radio view, independent of browser sessions. Each new request
 * acknowledges the previous fragment. Only a reset can start a full sync. */
static struct fbz encoder;
static struct app_state view;
static uint8_t old[APP_BYTES], pixels[APP_BYTES];
static unsigned active, expected;

unsigned app_reply(uint8_t *wire, const uint8_t *q, unsigned len, const struct app_feed *feed) {
    if (len != 9 || q[0] != APP_LINK || q[1] != APP_POLL)
        return 0;
    unsigned at = q[6] * 256u + q[7], event = q[8];
    int reset = event == APP_RESET;
    if (reset && !at) {
        view = (struct app_state){0};
        active = 1;
        event = TICK;
    } else if (!active || at != expected || event > HOME || (at && event))
        return 0;
    if (!at) {
        app_frame(pixels, &view, feed, event, 0, 0);
        if (reset)
            for (unsigned i = 0; i < APP_BYTES; i++)
                old[i] = ~pixels[i];
        fbz_begin(&encoder);
    }
    while (encoder.pos < APP_BYTES && !encoder.ready)
        fbz_feed(&encoder, old + encoder.pos, pixels + encoder.pos, APP_BYTES - encoder.pos);
    unsigned start = encoder.ready ? encoder.start : 0;
    uint8_t h[] = {APP_REPLY, q[2], q[3], q[4], q[5], start >> 8, start};
    unsigned n = encode_typed(wire, APP_LINK, h, sizeof h, encoder.buf, encoder.len);
    if (encoder.ready)
        fbz_sent(&encoder);
    expected = encoder.pos;
    if (expected == APP_BYTES) {
        memcpy(old, pixels, sizeof old);
        expected = 0;
    }
    return n;
}
