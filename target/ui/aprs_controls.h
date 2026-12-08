/* Semantic input reducer; hardware adapter must qualify events and view. */
#ifndef ID5100_APRS_CONTROLS_H
#define ID5100_APRS_CONTROLS_H
#include <stdint.h>
enum aprs_ui_event { UI_RELEASE, UI_OPEN, UI_BACK, UI_ARM, UI_DISARM, UI_LEAVE };
enum aprs_ui_navigation { UI_STAY, UI_SHOW, UI_CLOSE };
struct aprs_controls { uint8_t open, pressed; };
struct aprs_control_context {
    uint8_t home_entry_allowed; /* confirmed blank slot, resolved stock action 0 */
    uint8_t details_visible;    /* our actual view, not just a stale screen id */
    uint8_t service_ready;      /* combined SVC1 + timed runner rev3 */
};
struct aprs_control_result { uint8_t navigation, command, consumed; };
struct aprs_control_result aprs_controls_step(struct aprs_controls *,
    enum aprs_ui_event, const struct aprs_control_context *);
#endif
