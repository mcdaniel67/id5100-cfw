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
#include "web.h"
#include "esp_timer.h"
#include "esp_rom_gpio.h"
#include "rom/ets_sys.h"
#include "freertos/stream_buffer.h"
#include "local_config.h"
#include "phone_kiss.h"
#include "radio_api.h"
#include "esp_heap_caps.h"
#define AIS_ALLOC(n) heap_caps_malloc_prefer(n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
#include "ais_rx.h"
/* Phone -> radio KISS. MAIN refuses every frame until the TNC is switched on at
 * the radio (MENU > Modchip). */
static StreamBufferHandle_t phone_rx;
/* AIS bursts: the first one starts the decoder's task, which runs below this file's loop. */
static struct ais_rx ais;
static TaskHandle_t ais_task;
static void ais_loop(void *arg) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        ais_rx_decode(&ais);
    }
}
static void ais_piece(const uint8_t *p, unsigned n) {
    if (!ais_task && xTaskCreate(ais_loop, "ais", 3072, NULL, 1, &ais_task) != pdPASS) { ais_task = NULL; ais.dropped++; return; }
    if (ais_rx_piece(&ais, p, n)) xTaskNotifyGive(ais_task);
}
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
    if (phone_rx) {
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
    for (unsigned i = 0; i < n; i++) {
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
    struct pout_entry *e = pout_next(&outbox, ms_now());
    if (e) {
        unsigned n = pout_offer(wire, r->challenge, &outbox, e, ms_now());
        printf("phone kiss: offer req %u, %u bytes\n", e->req_id, e->q.len);
        send_to_main(wire, n, 2500);
    } else {
        send_to_main(wire, link_reply(wire, r, bridge_subscribed()), 2500);
    }
    web_phone(&outbox, atomic_load(&phone_dropped));
}
static struct pkiss pk;
/* KISS command 06 carries the same requests as the web page (radio_api.h). */
static void phone_command(unsigned id, const uint8_t *req, unsigned len) {
    static char out[RADIO_REPLY_MAX];
    static uint8_t wire[2 * RADIO_REPLY_MAX + 3];
    unsigned n = web_radio(req, len, out, sizeof out), w = 0;
    wire[w++] = END;
    wire[w++] = 0x06;
    for (unsigned i = 0; i < n; i++) w = stuff(wire, w, (uint8_t)out[i]);
    wire[w++] = END;
    deliver(id, wire, w);
}
static void phone_bytes(unsigned id) {
    uint8_t buf[128];
    size_t n;
    while (phone_rx && (n = xStreamBufferReceive(phone_rx, buf, sizeof buf, 0)) > 0) {
        for (size_t i = 0; i < n; i++) {
            const uint8_t *f;
            unsigned len;
            int r = pkiss_feed(&pk, buf[i], &f, &len);
            if (r == PKISS_OK) {
                r = pout_add_frame(&outbox, f, len, ms_now());
                printf("phone kiss: frame %u bytes -> %d\n", len, r);
                web_phone(&outbox, atomic_load(&phone_dropped));
            } else if (r == PKISS_COMMAND && radio_is_request(f, len)) {
                phone_command(id, f, len);
            } else if (r == PKISS_NOT_DATA || r == PKISS_COMMAND) {
                outbox.reasons[PKISS_NOT_DATA]++;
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
    phone_rx = xStreamBufferCreate(2048, 1);
    ESP_ERROR_CHECK(gpio_set_direction(11, GPIO_MODE_DISABLE));
    ESP_ERROR_CHECK(gpio_set_pull_mode(11, GPIO_FLOATING));
    uart_config_t cfg = {.baud_rate = LINK_BAUD,
                         .data_bits = UART_DATA_8_BITS,
                         .parity = UART_PARITY_DISABLE,
                         .stop_bits = UART_STOP_BITS_1,
                         .source_clk = UART_SCLK_DEFAULT};
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_1, 4096, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(UART_NUM_1, &cfg));
    /* Hand every byte up at once. The display streams continuously, so the
     * default FIFO-full threshold (~120 bytes) held a poll for >100 ms and
     * replies missed the 0.1 s challenge. At full speed 16 bytes is ~1 ms and
     * the RX timeout flushes the tail. */
    ESP_ERROR_CHECK(uart_set_rx_full_threshold(UART_NUM_1, LINK_BAUD > 38400 ? 16 : 1));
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
    vTaskPrioritySet(NULL, 2); /* above the AIS decoder: MAIN waits for answers */
    static struct parser p;
    static struct link_rx link;
    static uint8_t kiss[MAX_WIRE];
    uint32_t polled_at = ms_now();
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
        if (prev == id) phone_bytes(id);
        if (prev != id) {
            p.active = 0;
            phone_reset();
            prev = id;
            uart_flush_input(UART_NUM_1);
            continue;
        }
        const unsigned ship = ais_rx_take(&ais);
        if (ship) {
            web_frame(ais.frame, ship);
            if ((uint16_t)id != BLE_HS_CONN_HANDLE_NONE) deliver(id, kiss, encode(kiss, ais.frame, ship, 1));
        }
        web_ais(ais.bursts, ais.read, ais.shown, ais.dropped);
        for (int i = 0; i < n; i++) {
            unsigned len = feed(&p, bytes[i]);
            if (!len)
                continue;
            const uint8_t *ax;
            unsigned ax_len;
            const int event = link_rx_body(&link, p.data, len, &ax, &ax_len);
            if (event == LINK_EV_POLL || event == LINK_EV_INFO_REQUEST) polled_at = ms_now();
            switch (event) {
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
            case LINK_EV_INPUT_RESULT:
                web_rin_result(link.in_id, link.in_result);
                printf("remote input %u -> %u\n", link.in_id, link.in_result);
                break;
            case LINK_EV_MSG_RESULT:
                pout_result(&outbox, link.msg_req_id, link.msg_state, link.msg_result, ms_now());
                printf("phone kiss: req %u state %u result %u\n", link.msg_req_id, link.msg_state,
                       link.msg_result);
                web_phone(&outbox, atomic_load(&phone_dropped));
                break;
            case LINK_EV_RECEIPT:
                web_receipt(&link);
                break;
            case LINK_EV_BURST:
                ais_piece(ax, ax_len);
                break;
            case LINK_EV_STATE:
                web_state(&link);
                if (link_stuck(&polled_at, ms_now())) {
                    const uint8_t end = END;
                    printf("link: no polls, closing a broken frame\n");
                    send_to_main(&end, 1, 2500);
                }
                break;
            case LINK_EV_MEMORIES:
                web_memories(ax, ax_len);
                break;
            case LINK_EV_RECORD:
                web_record(ax, ax_len);
                break;
            case LINK_EV_SETTINGS:
                web_settings(ax, ax_len);
                break;
            case LINK_EV_STATS:
                web_link_stats(&link);
                break;
            }
        }
    }
}
