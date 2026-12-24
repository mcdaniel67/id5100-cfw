#pragma once
#include <stdint.h>
/* web.c: Wi-Fi station, heard-frame ring, web UI and OTA. */
void web_start(void);
struct app_feed;
void web_app_snapshot(struct app_feed *out);
void web_frame(const uint8_t *ax, unsigned len); /* one CRC-checked AX.25 frame, no FCS */
void web_ais(unsigned bursts, unsigned read, unsigned shown, unsigned dropped); /* ais_rx.h counters */
struct link_rx;
struct pout;
void web_phone(const struct pout *o, unsigned dropped); /* phone_kiss.h counters */
void web_head(const struct link_rx *r);       /* display commit: snapshot the published block */
void web_link_stats(const struct link_rx *r); /* radio-side link counters */
unsigned web_rin_offer(uint8_t *wire, const uint8_t seq[4], uint32_t now); /* 0 = nothing to offer */
void web_rin_result(uint16_t id, uint8_t result);

void web_memories(const uint8_t *body, unsigned len); /* LINK_T_MEMORIES after the type */
void web_record(const uint8_t *body, unsigned len); /* LINK_T_RECORD after the type */
void web_settings(const uint8_t *body, unsigned len); /* LINK_T_SETTINGS after the type */
void web_state(const struct link_rx *r);      /* LINK_T_STATE: both sides */
/* One Radio API request (radio_api.h), the same for HTTP and Bluetooth. */
unsigned web_radio(const uint8_t *req, unsigned len, char *out, unsigned size);

/* bridge.c */
int bridge_subscribed(void);

void web_receipt(const struct link_rx *r);
void web_identity(uint8_t ip[4], const char **build); /* for MENU > Modchip on the radio */
