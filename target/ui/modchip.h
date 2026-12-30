/* MENU > Modchip: the companion link's own top-level page (notes/LINK.md
 * "Modchip menu"). Pure model: rows from a view, keys to actions. The target
 * glue (aprs_target.c) fills the view from the link module's companion block
 * and the resident message state, and carries out the actions. */
#ifndef ID5100_MODCHIP_H
#define ID5100_MODCHIP_H
#include <stdint.h>

#define MODCHIP_SCREEN 0x24u      /* free stock screen 36, a copy of Version's record */
#define MODCHIP_GRANT_MIN 30u     /* front-panel remote-control grant */

enum modchip_link { MODCHIP_NO_MODULE, MODCHIP_QUIET, MODCHIP_ACTIVE };
enum modchip_row { MODCHIP_REMOTE, MODCHIP_TNC, MODCHIP_LINK_ROW };
enum modchip_key { MODCHIP_UP = 1, MODCHIP_DOWN, MODCHIP_OK };
enum modchip_action { MODCHIP_NONE, MODCHIP_GRANT, MODCHIP_ALWAYS, MODCHIP_REVOKE, MODCHIP_TNC_ON, MODCHIP_TNC_OFF,
                      MODCHIP_RETRY };                  /* revoke again, and store Off again */
/* Whether flash holds the Always/Off choice the page shows. */
enum modchip_store { MODCHIP_STORED, MODCHIP_STORING, MODCHIP_STORE_WAITS, MODCHIP_STORE_FAILED };

struct modchip_view {
    uint8_t link;                 /* enum modchip_link */
    uint8_t heard;                /* the XIAO has answered since the module started */
    uint8_t info;                 /* ip and build came from the XIAO */
    uint8_t tnc;                  /* phone KISS TNC: the phone may transmit */
    uint8_t tx_ready;             /* an APRS side with a transmit channel is up */
    uint8_t always;               /* remote control stays on, also after power-off */
    uint8_t searching;            /* polling, and too soon to call it absent */
    uint8_t store;                /* enum modchip_store; filled without a module too */
    uint8_t diagnostics, phone;   /* counters available, last reported phone state */
    uint32_t accepted, errors, invalid;
    uint32_t heard_s;             /* seconds since the XIAO last answered */
    uint32_t grant_s;             /* seconds left, 0 = off */
    uint8_t ip[4];
    char build[9];                /* NUL terminated, printable */
};

struct modchip_page {
    uint8_t selected;             /* enum modchip_row */
    uint8_t details;              /* read-only Link page */
};

/* Fill the format-9 text page: title in row 0 (or that Always/Off is not in
 * flash yet: after power-off the old choice would return), five list rows 2..6 with a
 * leading '>' on the selected one (aprs_adl_build.c adl_panel draws it). */
void modchip_render(const struct modchip_page *, const struct modchip_view *, uint8_t *page);
/* Returns what the radio should do; moves the cursor itself. */
unsigned modchip_key(struct modchip_page *, const struct modchip_view *, unsigned key);
#endif
