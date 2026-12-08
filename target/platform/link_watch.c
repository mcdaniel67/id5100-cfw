#include "link_watch.h"
void dbg_watch_reset(struct dbg_link_watch *w, uint32_t now)
{
    uint8_t *p = (uint8_t *)w;
    unsigned i;
    for (i = 0; i < sizeof *w; ++i) p[i] = 0;
    w->rx_at = w->tx_at = now;
    w->magic = DBG_LINK_MAGIC;
}
unsigned dbg_watch_step(struct dbg_link_watch *w, uint32_t now, unsigned partial,
                        unsigned owned_tx, uint16_t tx_index)
{
    unsigned result = 0;
    if (!partial || w->rx_bytes != w->rx_seen) {
        w->rx_seen = w->rx_bytes; w->rx_at = now;
    } else if ((uint32_t)(now - w->rx_at) >= DBG_LINK_TIMEOUT) {
        ++w->rx_resets; w->rx_at = now; result |= DBG_LINK_RESET_RX;
    }
    if (!owned_tx || !w->tx_owned || tx_index != w->tx_index) w->tx_at = now;
    else if ((uint32_t)(now - w->tx_at) >= DBG_LINK_TIMEOUT) {
        ++w->tx_resets; w->tx_at = now; result |= DBG_LINK_RESET_TX;
    }
    w->tx_owned = (uint8_t)owned_tx; w->tx_index = tx_index;
    return result;
}
