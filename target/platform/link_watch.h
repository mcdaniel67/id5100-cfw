#ifndef ID5100_LINK_WATCH_H
#define ID5100_LINK_WATCH_H
#include <stdint.h>
#define DBG_LINK_ADDR 0x1c260u
#define DBG_LINK_MAGIC 0x444c4b31u
#define DBG_LINK_TIMEOUT 2048u /* service passes: independent of the APRS clock */
#define DBG_LINK_RESET_RX 1u
#define DBG_LINK_RESET_TX 2u
struct dbg_link_watch {
    uint32_t magic, rx_bytes, rx_seen, rx_at, tx_at;
    uint16_t tx_index, rx_resets, tx_resets, uart_errors;
    uint8_t tx_owned, reserved[3];
};
typedef char dbg_watch_fits[(sizeof(struct dbg_link_watch) <= 0x90) ? 1 : -1];
void dbg_watch_reset(struct dbg_link_watch *, uint32_t now);
unsigned dbg_watch_step(struct dbg_link_watch *, uint32_t now, unsigned partial,
                        unsigned owned_tx, uint16_t tx_index);
#endif
