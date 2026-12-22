/* MENU > Modchip: the companion link's own top-level page (notes/LINK.md
 * "Modchip menu"). Pure model: rows from a view, keys to actions. The target
 * glue (aprs_target.c) fills the view from the link module's companion block
 * and the resident message state, and carries out the actions. */
#ifndef ID5100_MODCHIP_H
#define ID5100_MODCHIP_H
#include <stdint.h>

#define MODCHIP_SCREEN 0x24u      /* free stock screen 36, a copy of Version's record */
#define MODCHIP_GRANT_MIN 30u     /* front-panel remote-control grant */

enum modchip_link { MODCHIP_NO_MODULE, MODCHIP_QUIET, MODCHIP_9600, MODCHIP_153600 };
/* Apps is drawn first, and only when the module carries the launcher. */
enum modchip_row { MODCHIP_REMOTE, MODCHIP_MESSAGES, MODCHIP_APPS };
enum modchip_apps { MODCHIP_NO_APPS, MODCHIP_APPS_BUSY, MODCHIP_APPS_READY, MODCHIP_APPS_RUNNING };
enum modchip_key { MODCHIP_UP = 1, MODCHIP_DOWN, MODCHIP_OK };
enum modchip_action { MODCHIP_NONE, MODCHIP_GRANT, MODCHIP_REVOKE, MODCHIP_MSG_ON, MODCHIP_MSG_OFF, MODCHIP_LAUNCH };

struct modchip_view {
    uint8_t link;                 /* enum modchip_link */
    uint8_t heard;                /* the XIAO has answered since the module started */
    uint8_t info;                 /* ip and build came from the XIAO */
    uint8_t apps;                 /* enum modchip_apps */
    uint8_t messaging;            /* this build carries phone messaging */
    uint8_t searching;            /* polling, and too soon to call it absent */
    uint32_t heard_s;             /* seconds since the XIAO last answered */
    uint32_t grant_s, msg_s;      /* seconds left, 0 = off */
    uint8_t ip[4];
    char build[9];                /* NUL terminated, printable */
};

struct modchip_page {
    uint8_t selected;             /* enum modchip_row */
};

/* Fill the format-9 text page: title in row 0, five list rows 2..6 with a
 * leading '>' on the selected one (aprs_adl_build.c adl_panel draws it). */
void modchip_render(const struct modchip_page *, const struct modchip_view *, uint8_t *page);
/* Returns what the radio should do; moves the cursor itself. */
unsigned modchip_key(struct modchip_page *, const struct modchip_view *, unsigned key);
#endif
