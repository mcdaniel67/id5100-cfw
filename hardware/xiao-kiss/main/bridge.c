#include <stdatomic.h>
#include <stdio.h>
#include "driver/gpio.h"
#include "driver/uart.h"
#include "nvs_flash.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "host/util/util.h"
void ble_store_config_init(void); /* NimBLE store/config, declared as in IDF bleprph */
#include "frames.h"
#include "link_rx.h"
#include "link_speed.h"
#include "web.h"
#include "app_link.h"
#include "esp_timer.h"
#include "esp_rom_gpio.h"
#include "rom/ets_sys.h"
#include "freertos/stream_buffer.h"
#include "local_config.h"
#include "phone_msg.h"
/* Phone -> radio messaging is a build-time opt-in (local_config.h). Off: phone
 * writes are counted and discarded, exactly as before. On: MAIN still refuses
 * every request until the radio is locally authorized ('M'). */
#ifndef PHONE_MSG_TX
#define PHONE_MSG_TX 0
#endif
static StreamBufferHandle_t phone_rx;
static atomic_uint phone_dropped;
#include "soc/gpio_sig_map.h"

#define UUID(n)                                                                                    \
    BLE_UUID128_INIT(0xbb, 0x68, 0x1f, 0x96, 0xb0, 0x01, 0x49, 0xae, 0xc9, 0x46, 0x2a, 0xba, n, 0, \
                     0, 0)
static const ble_uuid128_t service = UUID(1), sink = UUID(2), source = UUID(3);
static uint16_t notify_handle;
static uint8_t own;
static atomic_uint session, ignored;
static unsigned epoch;
static void subscribe(uint16_t h) { atomic_store(&session, (++epoch << 16) | h); }
int bridge_subscribed(void) { return (uint16_t)atomic_load(&session) != BLE_HS_CONN_HANDLE_NONE; }
static int access_cb(uint16_t c, uint16_t a, struct ble_gatt_access_ctxt *ctx, void *arg) {
    if (ctx->op != BLE_GATT_ACCESS_OP_WRITE_CHR)
        return BLE_ATT_ERR_READ_NOT_PERMITTED;
    if (PHONE_MSG_TX && phone_rx) {
        uint8_t buf[512];
        uint16_t n = OS_MBUF_PKTLEN(ctx->om);
        if (n > sizeof buf || ble_hs_mbuf_to_flat(ctx->om, buf, sizeof buf, &n) ||
            xStreamBufferSend(phone_rx, buf, n, 0) != n)
            atomic_fetch_add(&phone_dropped, n); /* never block the BLE host */
        return 0;
    }
    atomic_fetch_add(&ignored, OS_MBUF_PKTLEN(ctx->om));
    return 0;
}
static const struct ble_gatt_svc_def services[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY,
     .uuid = &service.u,
     .characteristics =
         (struct ble_gatt_chr_def[]){{.uuid = &sink.u,
                                      .access_cb = access_cb,
                                      .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP},
                                     {.uuid = &source.u,
                                      .access_cb = access_cb,
                                      .flags = BLE_GATT_CHR_F_NOTIFY,
                                      .val_handle = &notify_handle},
                                     {0}}},
    {0}};
static void advertise(void);
static int gap(struct ble_gap_event *e, void *arg) {
    switch (e->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (e->connect.status)
            advertise();
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        subscribe(BLE_HS_CONN_HANDLE_NONE);
        advertise();
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        /* The phone still holds an old key for us (e.g. our store was wiped):
         * forget our side and let it pair afresh instead of failing forever. */
        struct ble_gap_conn_desc d;
        if (!ble_gap_conn_find(e->repeat_pairing.conn_handle, &d))
            ble_store_util_delete_peer(&d.peer_id_addr);
        printf("repeat pairing: old bond dropped\n");
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    case BLE_GAP_EVENT_ENC_CHANGE:
        printf("encryption %s\n", e->enc_change.status ? "failed" : "on");
        break;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (e->subscribe.attr_handle == notify_handle) {
            subscribe(e->subscribe.cur_notify ? e->subscribe.conn_handle : BLE_HS_CONN_HANDLE_NONE);
            printf("KISS notifications %u\n", e->subscribe.cur_notify);
        }
        break;
    }
    return 0;
}
static void advertise(void) {
    struct ble_hs_adv_fields f = {.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
                                  .uuids128 = &service,
                                  .num_uuids128 = 1,
                                  .uuids128_is_complete = 1,
                                  .name = (const uint8_t *)"ID5100RX",
                                  .name_len = 8,
                                  .name_is_complete = 1};
    struct ble_gap_adv_params p = {.conn_mode = BLE_GAP_CONN_MODE_UND,
                                   .disc_mode = BLE_GAP_DISC_MODE_GEN};
    ESP_ERROR_CHECK(ble_gap_adv_set_fields(&f));
    ESP_ERROR_CHECK(ble_gap_adv_start(own, NULL, BLE_HS_FOREVER, &p, gap, NULL));
}
static void sync_host(void) {
    ESP_ERROR_CHECK(ble_hs_id_infer_auto(0, &own));
    advertise();
}
static void reset_host(int reason) { subscribe(BLE_HS_CONN_HANDLE_NONE); }
static void host(void *arg) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static int deliver(unsigned id, uint8_t *buf, unsigned n) {
    uint16_t conn = id;
    for (unsigned retries = 0; n;) {
        if (atomic_load(&session) != id)
            return 0;
        unsigned mtu = ble_att_mtu(conn);
        if (mtu < 23)
            return 0;
        unsigned chunk = n < mtu - 3 ? n : mtu - 3;
        struct os_mbuf *om = ble_hs_mbuf_from_flat(buf, chunk);
        /* NimBLE consumes om even on failure. */
        int rc = om ? ble_gatts_notify_custom(conn, notify_handle, om) : BLE_HS_ENOMEM;
        if (rc) {
            if ((rc != BLE_HS_ENOMEM && rc != BLE_HS_EBUSY) || ++retries > 10)
                return 0;
            vTaskDelay(1);
        } else {
            buf += chunk;
            n -= chunk;
            retries = 0;
        }
    }
    return 1;
}
/* Idle high comes from the radio pull-up. Never source a high on D6.
 * Space bytes for the foreground RX610 poller (one RDR read per pass, ~0.9 ms):
 * 1.04 ms per byte plus a 2.5 ms gap. Every frame must land before the module's
 * next poll replaces its challenge (0.1 s while remote control is on); the old
 * 2-tick gap (~20 ms/byte) made status replies stale and refused. */
static void send_to_main(const uint8_t *wire, unsigned n, unsigned gap_us) {
    ESP_ERROR_CHECK(gpio_set_level(11, 1));
    ESP_ERROR_CHECK(gpio_od_enable(11));
    ESP_ERROR_CHECK(gpio_set_direction(11, GPIO_MODE_OUTPUT_OD));
    /* gpio_set_direction selects plain GPIO. Route UART after that. */
    esp_rom_gpio_connect_out_signal(11, U1TXD_OUT_IDX, false, false);
    if (!gap_us) { /* MAIN buffers reception: one unbroken burst */
        uart_write_bytes(UART_NUM_1, wire, n);
        uart_wait_tx_done(UART_NUM_1, pdMS_TO_TICKS(50));
    } else for (unsigned i = 0; i < n; i++) {
        if (uart_write_bytes(UART_NUM_1, wire + i, 1) != 1 ||
            uart_wait_tx_done(UART_NUM_1, pdMS_TO_TICKS(50)) != ESP_OK) break;
        ets_delay_us(gap_us);
    }
    ESP_ERROR_CHECK(gpio_set_direction(11, GPIO_MODE_DISABLE));
}
static struct pout outbox;
static uint32_t ms_now(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
static void reply_to_main(const struct link_rx *r) {
    static int64_t last;
    int64_t now = esp_timer_get_time();
    uint8_t wire[MAX_WIRE];
    /* Remote head input first and unthrottled: it is the latency-sensitive one,
     * and it only flows while the radio authorized remote control. */
    unsigned in = web_rin_offer(wire, r->challenge, ms_now());
    if (in) {
        last = now;
        send_to_main(wire, in, 2500);
        return;
    }
    if (last && now - last < 500000) return;   /* routine replies stay sparse */
    last = now;
    struct pout_entry *e = PHONE_MSG_TX ? pout_next(&outbox, ms_now()) : 0;
    if (e) {
        unsigned n = pout_offer(wire, r->challenge, &outbox, e, ms_now());
        printf("phone msg: offer req %u (%s)\n", e->req_id, e->q.kind == LINK_MSG_ACK ? "ack" : "text");
        send_to_main(wire, n, 2500);
    } else {
        send_to_main(wire, link_reply(wire, r, bridge_subscribed()), 2500);
    }
    web_phone_msg(&outbox, atomic_load(&phone_dropped), PHONE_MSG_TX);
}
static struct pkiss pk;
static void phone_bytes(void) {
    uint8_t buf[128];
    size_t n;
    while (phone_rx && (n = xStreamBufferReceive(phone_rx, buf, sizeof buf, 0)) > 0) {
        for (size_t i = 0; i < n; i++) {
            const uint8_t *f;
            unsigned len;
            int r = pkiss_feed(&pk, buf[i], &f, &len);
            if (r == PMSG_OK) {
                r = pout_add_frame(&outbox, f, len, ms_now());
                printf("phone msg: frame %u bytes -> %d\n", len, r);
                web_phone_msg(&outbox, atomic_load(&phone_dropped), PHONE_MSG_TX);
            } else if (r == PMSG_NOT_DATA) {
                outbox.reasons[PMSG_NOT_DATA]++;
            }
        }
    }
}
static void phone_reset(void) {
    /* A new BLE session: drop any partial frame from the old one. */
    if (phone_rx) xStreamBufferReset(phone_rx);
    pkiss_reset(&pk);
}

void app_main(void) {
    if (PHONE_MSG_TX) phone_rx = xStreamBufferCreate(2048, 1);
    ESP_ERROR_CHECK(gpio_set_direction(11, GPIO_MODE_DISABLE));
    ESP_ERROR_CHECK(gpio_set_pull_mode(11, GPIO_FLOATING));
    uart_config_t cfg = {.baud_rate = 9600,
                         .data_bits = UART_DATA_8_BITS,
                         .parity = UART_PARITY_DISABLE,
                         .stop_bits = UART_STOP_BITS_1,
                         .source_clk = UART_SCLK_DEFAULT};
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_1, 4096, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(UART_NUM_1, &cfg));
    /* Hand every byte up at once. The display streams continuously, so the
     * default FIFO-full threshold (~120 bytes) held a poll for >100 ms and
     * replies missed the 0.1 s challenge. ~1k interrupts/s at 9600. */
    ESP_ERROR_CHECK(uart_set_rx_full_threshold(UART_NUM_1, 1));
    ESP_ERROR_CHECK(uart_set_rx_timeout(UART_NUM_1, 1));
    ESP_ERROR_CHECK(uart_set_pin(UART_NUM_1, -1, 12, -1, -1));
    ESP_ERROR_CHECK(gpio_set_pull_mode(12, GPIO_FLOATING));
    subscribe(BLE_HS_CONN_HANDLE_NONE);
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.sync_cb = sync_host;
    ble_hs_cfg.reset_cb = reset_host;
    /* Just Works bonding, keys persisted in NVS (CONFIG_BT_NIMBLE_NVS_PERSIST) so a
     * reboot or OTA doesn't strand the phone's bond and spam "tap to pair". */
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_store_config_init();
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ESP_ERROR_CHECK(ble_svc_gap_device_name_set("ID5100RX"));
    ESP_ERROR_CHECK(ble_gatts_count_cfg(services));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(services));
    nimble_port_freertos_init(host);
    web_start();
    static struct parser p;
    static struct link_rx link;
    static struct lspeed speed;
    lspeed_init(&speed);
    web_link_speed(lspeed_baud(&speed), 0, 0, 0);
    static uint8_t kiss[MAX_WIRE];
    unsigned prev = atomic_load(&session);
    for (;;) {
        uint8_t bytes[64];
        /* Block for the first byte only, then take what is already buffered:
         * waiting to fill 64 bytes delayed polls by up to 60 ms. */
        int n = uart_read_bytes(UART_NUM_1, bytes, 1, pdMS_TO_TICKS(30));
        if (n == 1) {
            size_t more = 0;
            if (uart_get_buffered_data_len(UART_NUM_1, &more) == ESP_OK && more) {
                int m = uart_read_bytes(UART_NUM_1, bytes + 1, more < sizeof bytes - 1 ? more : sizeof bytes - 1, 0);
                if (m > 0) n += m;
            }
        }
        unsigned id = atomic_load(&session);
        if (PHONE_MSG_TX) phone_bytes();
        if (lspeed_expired(&speed, ms_now())) { /* MAIN went quiet or back to 9600 */
            uart_set_baudrate(UART_NUM_1, lspeed_baud(&speed));
            uart_set_rx_full_threshold(UART_NUM_1, 1);
            p.active = 0;
            printf("link: back to %u baud\n", lspeed_baud(&speed));
            web_link_speed(lspeed_baud(&speed), speed.switches, speed.fallbacks, speed.refused);
        }
        if (prev != id) {
            p.active = 0;
            phone_reset();
            prev = id;
            uart_flush_input(UART_NUM_1);
            continue;
        }
        for (int i = 0; i < n; i++) {
            unsigned len = feed(&p, bytes[i]);
            if (!len)
                continue;
            lspeed_valid(&speed, ms_now());
            if (p.data[0] == APP_LINK) {
                if (len == 9 && lspeed_apps(&speed)) {
                    static struct app_feed snapshot;
                    static uint8_t wire[APP_WIRE];
                    if (!p.data[6] && !p.data[7]) web_app_snapshot(&snapshot);
                    unsigned count = app_reply(wire, p.data, len, &snapshot);
                    /* Display-only replies at 9600 already take 1042 us per byte.
                     * Keep extra margin for MAIN polling without pacing every
                     * pixel byte like a phone command. */
                    if (count) send_to_main(wire, count, speed.burst ? 0 : 1800);
                }
                continue;
            }
            const uint8_t *ax;
            unsigned ax_len;
            switch (link_rx_body(&link, p.data, len, &ax, &ax_len)) {
            case LINK_EV_AX25: {
                web_frame(ax, ax_len);
                int sent = (uint16_t)id != BLE_HS_CONN_HANDLE_NONE &&
                           deliver(id, kiss, encode(kiss, ax, ax_len, 1));
                printf("AX25=%u queued=%d ignored=%u\n", ax_len, sent, atomic_load(&ignored));
                break;
            }
            case LINK_EV_COMMIT:
                web_head(&link);
                break;
            case LINK_EV_POLL:
                reply_to_main(&link);
                break;
            case LINK_EV_INFO_REQUEST: { /* rx7: the radio's Modchip page asks who we are */
                uint8_t wire[2 * LINK_INFO_REPLY_LEN + 4], ip[4];
                const char *build;
                web_identity(ip, &build);
                send_to_main(wire, link_info_reply(wire, &link, ip, build), 2500);
                break;
            }
            case LINK_EV_CAPS_OFFER: /* link4 step-up: accept at 9600, then switch */
                if (lspeed_offer_ok(&speed, link.caps_brr)) {
                    uint8_t wire[16];
                    send_to_main(wire, link_caps_accept(wire, &link), 2500);
                    uart_set_baudrate(UART_NUM_1, 153600);
                    uart_set_rx_full_threshold(UART_NUM_1, 16); /* ~15 KB/s; RX timeout flushes the tail */
                    lspeed_switch(&speed, ms_now());
                    p.active = 0;
                    i = n; /* the rest of this read was 9600 bytes */
                    printf("link: 153600 baud\n");
                }
                web_link_speed(lspeed_baud(&speed), speed.switches, speed.fallbacks, speed.refused);
                break;
            case LINK_EV_INPUT_RESULT:
                web_rin_result(link.in_id, link.in_result);
                printf("remote input %u -> %u\n", link.in_id, link.in_result);
                break;
            case LINK_EV_MSG_RESULT:
                pout_result(&outbox, link.msg_req_id, link.msg_state, link.msg_result, ms_now());
                printf("phone msg: req %u state %u result %u\n", link.msg_req_id, link.msg_state,
                       link.msg_result);
                web_phone_msg(&outbox, atomic_load(&phone_dropped), PHONE_MSG_TX);
                break;
            case LINK_EV_RECEIPT:
                web_receipt(&link);
                break;
            case LINK_EV_STATS:
                web_link_stats(&link);
                break;
            }
        }
    }
}
