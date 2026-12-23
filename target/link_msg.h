/* Phone KISS TNC: the RAM-module mailbox and the resident state (notes/LINK.md
 * "Phone KISS TNC"). A request is one AX.25 UI frame as the phone wrote it, no
 * FCS. The resident runner validates it, applies identity, duplicate, rate and
 * on/off rules, and transmits it through the same single pending opportunity
 * as a manual beacon. */
#ifndef ID5100_LINK_MSG_H
#define ID5100_LINK_MSG_H
#include <stdint.h>

#define LINK_FRAME_MAX 126u         /* APRS_FRAME_MAX less the FCS */

/* Mailbox in the module window, outside any module image. Neighbours in the
 * window, checked below at compile time:
 *   0x1E400..0x1E5FF  update-entry.bin budget (276 B today; its build checks
 *                     the size). It runs only with no RAM module loaded, and
 *                     the resident reads this box only while a module is.
 *   0x1E800           RX state (not module memory)
 * Written by the module, consumed by the resident (INTEGRATED_BUILD + COMPANION). */
#define LINK_MSG_BOX_ADDR 0x0001e700u
#define LINK_MSG_BOX_MAGIC 0x4c4d4231u  /* "LMB1", written last by the module */
#define LINK_MSG_UTIL_LO 0x0001e400u
#define LINK_MSG_UTIL_HI 0x0001e600u
#define LINK_MSG_WINDOW_END 0x0001e800u

enum link_msg_box_state {
    LINK_BOX_EMPTY = 0,
    LINK_BOX_OFFERED = 1,   /* module: request ready for the resident */
    LINK_BOX_ACCEPTED = 2,  /* resident: queued for the next TX opportunity */
    LINK_BOX_REJECTED = 3,  /* resident: refused, see result */
    LINK_BOX_SENT = 4,      /* resident: the frame was modulated and released */
    LINK_BOX_FAILED = 5,    /* resident: accepted, then not transmitted (no retry) */
};
enum link_msg_result {
    LINK_MSG_OK = 0,
    LINK_MSG_UNAUTHORIZED = 1,  /* the TNC is off on the radio */
    LINK_MSG_INVALID = 2,       /* not a frame we send */
    LINK_MSG_IDENTITY = 3,      /* source base call is not this station's */
    LINK_MSG_DUPLICATE = 4,     /* same request accepted < LINK_MSG_DUP_MS ago */
    LINK_MSG_RATE = 5,          /* token bucket empty */
    LINK_MSG_BUSY = 6,          /* runner not idle / no APRS TX owner */
    LINK_MSG_CANCELLED = 7,     /* disarm, fault, owner change, mailbox changed */
    LINK_MSG_INTERRUPTED = 8,   /* voice PTT or band change during TX */
};

struct link_msg_req {           /* the validated, CRC-covered part */
    uint8_t len;
    uint8_t frame[LINK_FRAME_MAX]; /* addresses, 03 F0, info; zero filled */
};

struct link_msg_box {
    uint32_t magic;
    uint16_t req_id;            /* module-assigned, changes per new request */
    uint8_t state, result;      /* state/result written by the resident after OFFERED */
    struct link_msg_req req;
    uint16_t crc;               /* CRC-16/X.25 over req, big-endian */
};

typedef char link_msg_box_after_util[
    LINK_MSG_BOX_ADDR >= LINK_MSG_UTIL_HI ? 1 : -1];
typedef char link_msg_box_in_window[
    LINK_MSG_BOX_ADDR + sizeof(struct link_msg_box) <= LINK_MSG_WINDOW_END ? 1 : -1];

/* Resident state, inside our staged-slot metadata reservation after the slot. */
#define LINK_MSG_STATE_ADDR 0x0001c4c0u
#define LINK_MSG_STATE_MAGIC 0x4d534732u /* "MSG2"; MSG1 had a 30-minute expiry */
#define LINK_MSG_DUP_MS 10000u           /* an app retry comes later than this */
#define LINK_MSG_TOKENS 5u               /* burst */
#define LINK_MSG_REFILL_MS 10000u        /* one token per 10 s: 6/min sustained */
#define LINK_MSG_DUPS 3u

struct link_msg_state {
    uint32_t magic;
    uint32_t hash, refill_ms;   /* hash of the request in flight */
    uint32_t dup_hash[LINK_MSG_DUPS], dup_ms[LINK_MSG_DUPS];
    uint16_t req_id;            /* request in flight */
    uint8_t authorized, active; /* authorized: the TNC is on. active: BEACON_MESSAGE owns the runner */
    uint8_t tokens, dup_next, sent, rejected;
};
typedef char link_msg_state_fits[sizeof(struct link_msg_state) <= 0x40u ? 1 : -1];
#endif
