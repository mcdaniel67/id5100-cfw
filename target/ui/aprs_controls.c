#include "aprs_controls.h"
struct aprs_control_result aprs_controls_step(struct aprs_controls *s,
    enum aprs_ui_event event, const struct aprs_control_context *ctx)
{
    struct aprs_control_result out = {UI_STAY, 0, 0};
    if (event == UI_RELEASE) { s->pressed = 0; return out; }
    if (event == UI_LEAVE) {
        s->open = 0; s->pressed = 1; /* held touch cannot act on the next page */
        return out;
    }
    if (s->pressed) return out;
    s->pressed = 1;
    if (event == UI_OPEN) {
        if (ctx->home_entry_allowed && !s->open) {
            s->open = 1; out.navigation = UI_SHOW; out.consumed = 1;
        }
        return out; /* entering details can never arm or disarm */
    }
    if (!s->open || !ctx->details_visible) return out;
    if (event == UI_BACK) {
        s->open = 0; out.navigation = UI_CLOSE; out.consumed = 1;
    } else if (ctx->service_ready && (event == UI_ARM || event == UI_DISARM)) {
        out.command = event == UI_ARM ? 'A' : 'D'; out.consumed = 1;
    }
    return out;
}
