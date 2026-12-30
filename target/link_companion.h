/* Modchip companion block: the link module (rx7) and the resident MENU >
 * Modchip page share this 64-byte block at the end of the module window
 * (notes/LINK.md "Modchip menu"). The module owns every field except
 * `request` and `watch`, which the resident writes and the module consumes,
 * and the `set_` request, which both take turns on.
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
#define LINK_COMP_DIAGNOSTICS 1u
#define LINK_COMP_REVOKE 0xffffffffu  /* request: end the remote-control grant */
#define LINK_LIST_ADDR 0x0001e6e0u    /* 32 B between the TX buffer and the message box */
#define LINK_COMP_NEVER 0xffffffffu   /* peer_age before any accepted reply */
#define LINK_COMP_PASSES_PER_S 1130u  /* main-loop passes, approximate */

enum { LINK_LIST_MEMORIES = 0x0e, LINK_LIST_SETTINGS = 0x0f, LINK_LIST_RECORD = 0x10 }; /* LINK_T_* (frames.h) */
enum link_set_state { LINK_SET_IDLE = 0, LINK_SET_REQUESTED = 1, LINK_SET_DONE = 2 };
enum link_comp_link { LINK_COMP_IDLE = 0, LINK_COMP_ACTIVE = 1 };

struct link_companion {
    uint32_t magic;       /* module, written every pass */
    uint32_t passes;      /* module pass counter: the resident checks it moves */
    uint32_t grant_left;  /* passes left in the remote-control grant, 0 = off */
    uint32_t peer_age;    /* passes since the XIAO last answered, or NEVER */
    uint8_t version;      /* older modules may leave this untouched */
    uint8_t link;         /* enum link_comp_link: is SCI4 running */
    uint8_t phone;        /* a phone is subscribed (last reply) */
    uint8_t info;         /* 1: ip and xver came from the XIAO */
    uint8_t ip[4];        /* XIAO station address, 0.0.0.0 = not joined */
    char xver[8];         /* XIAO build, e.g. "bce8a78", NUL padded */
    uint32_t request;     /* resident: grant this many passes, or REVOKE; module zeroes */
    uint8_t watch;        /* resident: page open; module keeps polling while set */
    uint8_t reserved[3];
    /* One radio_set() request (radio_set.h). Module: value, what, side, then
     * REQUESTED. Resident: result, then DONE. Older residents leave it alone. */
    uint32_t set_value;
    uint8_t set_what, set_side;
    uint8_t set_state;    /* enum link_set_state */
    uint8_t set_result;   /* LINK_IN_* */
    /* Nonzero: a memory or settings body of this length is ready at LINK_LIST_ADDR.
     * The module sends it and zeroes this; the resident then fills the next. */
    uint8_t list_len;
    uint8_t list_type;    /* LINK_LIST_*; set before list_len */
    /* Require version 1 and diagnostics_pass tracking the low half of passes
     * across advancing samples. Older modules can leave stale bytes here. */
    uint16_t diagnostics_pass;
    uint32_t accepted, errors, invalid; /* replies, UART faults, rejected frames */
};

typedef char link_companion_size[sizeof(struct link_companion) == 64u ? 1 : -1];
#endif
