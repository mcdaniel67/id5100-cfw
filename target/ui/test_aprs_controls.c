#include "aprs_controls.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    struct aprs_controls s = {0};
    struct aprs_control_context ctx = {0, 0, 1};
    struct aprs_control_result r;
    r = aprs_controls_step(&s, UI_ARM, &ctx); assert(!r.command && !r.consumed);
    aprs_controls_step(&s, UI_RELEASE, &ctx);
    r = aprs_controls_step(&s, UI_OPEN, &ctx); assert(!s.open && !r.consumed);
    aprs_controls_step(&s, UI_RELEASE, &ctx); ctx.home_entry_allowed = 1;
    r = aprs_controls_step(&s, UI_OPEN, &ctx);
    assert(s.open && r.navigation == UI_SHOW && !r.command);
    ctx.details_visible = 1;
    r = aprs_controls_step(&s, UI_ARM, &ctx); assert(!r.command); /* same held touch */
    aprs_controls_step(&s, UI_RELEASE, &ctx);
    r = aprs_controls_step(&s, UI_ARM, &ctx); assert(r.command == 'A' && r.consumed);
    r = aprs_controls_step(&s, UI_ARM, &ctx); assert(!r.command); /* repeated/held */
    aprs_controls_step(&s, UI_RELEASE, &ctx);
    r = aprs_controls_step(&s, UI_DISARM, &ctx); assert(r.command == 'D');
    aprs_controls_step(&s, UI_RELEASE, &ctx); ctx.service_ready = 0;
    r = aprs_controls_step(&s, UI_ARM, &ctx); assert(!r.command);
    ctx.service_ready = 1; r = aprs_controls_step(&s, UI_ARM, &ctx); assert(!r.command);
    aprs_controls_step(&s, UI_RELEASE, &ctx);
    r = aprs_controls_step(&s, UI_BACK, &ctx);
    assert(!s.open && r.navigation == UI_CLOSE && !r.command);
    aprs_controls_step(&s, UI_RELEASE, &ctx);
    aprs_controls_step(&s, UI_OPEN, &ctx);
    aprs_controls_step(&s, UI_RELEASE, &ctx);
    ctx.details_visible = 0;
    r = aprs_controls_step(&s, UI_ARM, &ctx); assert(!r.command);
    aprs_controls_step(&s, UI_LEAVE, &ctx); assert(!s.open);
    r = aprs_controls_step(&s, UI_OPEN, &ctx); assert(!s.open && !r.command);
    puts("APRS controls: explicit arm/disarm, view/service guards, hold/repeat and leave passed");
    return 0;
}
