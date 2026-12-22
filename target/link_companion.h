/* Modchip companion block: the link module (rx7) and the resident MENU >
 * Modchip page share this 64-byte block at the end of the module window
 * (notes/LINK.md "Modchip menu"). The module owns every field except
 * `request`, `watch` and `launch`, which the resident writes and the module consumes.
 *
 * The block is outside the module image, so it holds garbage (or a stale
 * copy) until a module that knows it runs. The resident trusts it only while
 * the platform's module pointer is set, the magic matches and `passes`
 * advances. A module clears `request` on its first pass, so a request left
 * from an earlier module can never grant anything. */
#ifndef ID5100_LINK_COMPANION_H
#define ID5100_LINK_COMPANION_H
#include <stdint.h>

#define LINK_COMP_ADDR 0x0001e7c0u
#define LINK_COMP_MAGIC 0x4c434231u   /* "LCB1" */
#define LINK_COMP_REVOKE 0xffffffffu  /* request: end the remote-control grant */
#define LINK_COMP_NEVER 0xffffffffu   /* peer_age before any accepted reply */
#define LINK_COMP_PASSES_PER_S 1130u  /* main-loop passes, approximate */

/* `apps`, rewritten every pass by a launcher module. Other values, including
 * whatever RAM held, mean this module has no launcher. */
enum link_comp_apps { LINK_COMP_APPS_BUSY = 0xa0, LINK_COMP_APPS_READY = 0xa1, LINK_COMP_APPS_RUNNING = 0xa2 };

enum link_comp_link { LINK_COMP_IDLE = 0, LINK_COMP_SLOW = 1, LINK_COMP_FAST = 2 };

struct link_companion {
    uint32_t magic;       /* module, written every pass */
    uint32_t passes;      /* module pass counter: the resident checks it moves */
    uint32_t grant_left;  /* passes left in the remote-control grant, 0 = off */
    uint32_t peer_age;    /* passes since the XIAO last answered, or NEVER */
    uint8_t version;      /* 0 in rx7; the magic names the layout */
    uint8_t link;         /* enum link_comp_link: SCI4 running, and at what rate */
    uint8_t phone;        /* a phone is subscribed (last reply) */
    uint8_t info;         /* 1: ip and xver came from the XIAO */
    uint8_t ip[4];        /* XIAO station address, 0.0.0.0 = not joined */
    char xver[8];         /* XIAO build, e.g. "bce8a78", NUL padded */
    uint32_t request;     /* resident: grant this many passes, or REVOKE; module zeroes */
    uint8_t watch;        /* resident: page open; module keeps polling while set */
    uint8_t launch;       /* resident: open the launcher on this page; module zeroes */
    uint8_t apps;         /* module: enum link_comp_apps */
    uint8_t reserved[25];
};

typedef char link_companion_size[sizeof(struct link_companion) == 64u ? 1 : -1];
#endif
