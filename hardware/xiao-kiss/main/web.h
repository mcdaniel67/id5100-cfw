#pragma once
#include <stdint.h>
/* web.c: Wi-Fi station, heard-frame ring, web UI and OTA. */
void web_start(void);
struct app_feed;
void web_app_snapshot(struct app_feed *out);
void web_frame(const uint8_t *ax, unsigned len); /* one CRC-checked AX.25 frame, no FCS */
struct link_rx;
struct pout;
void web_phone_msg(const struct pout *o, unsigned dropped, int enabled); /* phone_msg.h counters */
void web_head(const struct link_rx *r);       /* display commit: snapshot the published block */
void web_link_stats(const struct link_rx *r); /* radio-side link counters */
unsigned web_rin_offer(uint8_t *wire, const uint8_t seq[4], uint32_t now); /* 0 = nothing to offer */
void web_rin_result(uint16_t id, uint8_t result);
void web_link_speed(unsigned baud, unsigned switches, unsigned fallbacks, unsigned refused); /* link4 */
/* bridge.c */
int bridge_subscribed(void);

void web_receipt(const struct link_rx *r);
void web_identity(uint8_t ip[4], const char **build); /* for MENU > Modchip on the radio */
