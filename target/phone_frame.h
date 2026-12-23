/* Phone KISS TNC rules, without hardware access (host-tested in
 * test_phone_frame.c; used by beacon_run.c). See target/link_msg.h. */
#ifndef PHONE_FRAME_H
#define PHONE_FRAME_H
#include <stdint.h>
#include "aprs_packet.h"
#include "link_msg.h"

/* LINK_MSG_OK, or why the frame is refused. It must be a well-formed AX.25 UI
 * frame that no digipeater has repeated, from this station's own call (any
 * SSID). What it says is the phone's business. */
unsigned phone_frame_validate(const struct link_msg_req *r, const struct aprs_call *station);
/* Validate, then encode the phone's frame unchanged. */
int phone_frame_build(const struct link_msg_req *r, const struct aprs_call *station,
                      struct aprs_packet *out);
uint32_t phone_frame_hash(const struct link_msg_req *r);
uint16_t phone_frame_crc(const struct link_msg_req *r);

/* Gate state lives in struct link_msg_state; times are qualified ms. */
void phone_frame_gate_reset(struct link_msg_state *s, uint32_t now);
int phone_frame_authorized(const struct link_msg_state *s);
/* LINK_MSG_OK (and a token is spent), LINK_MSG_DUPLICATE or LINK_MSG_RATE. */
unsigned phone_frame_admit(struct link_msg_state *s, uint32_t hash, uint32_t now);
void phone_frame_remember(struct link_msg_state *s, uint32_t hash, uint32_t now);
void phone_frame_forget(struct link_msg_state *s, uint32_t hash);
#endif
