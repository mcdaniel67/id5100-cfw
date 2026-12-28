/* Wi-Fi side of ID5100RX: home-LAN station, heard-frame ring, a small web UI
 * and token-gated OTA. The radio link and BLE KISS stay in bridge.c; this file
 * only ever reads frames that bridge.c already CRC-checked.
 *
 * Endpoints (all on port 80):
 *   GET  /             map + heard list (index.html, decodes AX.25 in the browser)
 *   GET  /api/frames   ?since=SEQ -> {"now":ms,"seq":N,"frames":[{"s":seq,"t":ms,"h":"hex"}]}
 *   GET  /api/radio    both sides, live; POST: one Radio API request (radio_api.h)
 *   GET  /api/status   uptime, counters, Wi-Fi, running partition, build
 *   POST /api/ota      raw app .bin, header X-Token: OTA_TOKEN -> reboot into it
 *
 * A freshly OTA'd image boots PENDING_VERIFY and is only marked valid once it
 * has an IP and the HTTP server is up, i.e. once it can be OTA'd again. Any
 * reset before that rolls back to the previous image. */
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "mdns.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "frames.h"
#include "heard.h"
#include "link_rx.h"
#include "phone_kiss.h"
#include "remote_in.h"
#include "esp_heap_caps.h"
#include "ping/ping_sock.h"
#include "wifi_watch.h"
static struct wifi_watch watch;
/* Internal RAM is what Wi-Fi, BLE and task stacks need; the 8 MB of PSRAM is for our own large data. */
#define INTERNAL (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
static void *book_alloc(size_t n) { /* without PSRAM the list stops while Wi-Fi and BLE still have room */
    void *p = heap_caps_malloc(n, PSRAM);
    return p || heap_caps_get_free_size(INTERNAL) <= 24000 ? p : heap_caps_malloc(n, INTERNAL);
}
#define RADIO_BOOK_ALLOC(n) book_alloc(n)
#include "radio_api.h"
#include "local_config.h"
#include "web.h"
#include "apps.h"

static struct heard *heard; /* 48 KB, allocated before `lock`; for the web page; browsers keep their own history */
static SemaphoreHandle_t lock;
static atomic_uint frames_total, ota_ok, ota_fail;
static atomic_int connected;
static esp_netif_t *sta;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

void web_frame(const uint8_t *ax, unsigned len) {
    if (!lock || len > MAX_AX)
        return;
    xSemaphoreTake(lock, portMAX_DELAY);
    heard_add(heard, ax, len, now_ms());
    xSemaphoreGive(lock);
    atomic_fetch_add(&frames_total, 1);
}

static atomic_uint ais_count[4];
void web_ais(unsigned bursts, unsigned read, unsigned shown, unsigned dropped) {
    atomic_store(&ais_count[0], bursts); atomic_store(&ais_count[1], read);
    atomic_store(&ais_count[2], shown); atomic_store(&ais_count[3], dropped);
}

/* ---- head mirror (link v0) ---- */
#define FB_BYTES (320 * 128 / 8) /* head framebuffer: 16 pages x 320 columns */
static uint8_t head_block[LINK_BLOCK], fb[FB_BYTES];
static uint32_t head_seq, head_at_ms, fb_count, fb_seq, fb_at_ms;
static uint8_t head_complete, fb_valid;
static struct link_rx link_view; /* counters only (blocks are copied separately) */
static uint32_t stats_at_ms;
static struct rin remote;       /* remote_in.h */
static struct radio_book book;
static struct radio_view radio = {.book = &book}; /* radio_api.h */

void web_head(const struct link_rx *r) {
    if (!lock)
        return;
    xSemaphoreTake(lock, portMAX_DELAY);
    /* +0x440 is MAIN's publish marker: it ticks on every send and never changes
     * pixels (the renderer re-seeds it), so it alone is not a new screen. */
    if (memcmp(head_block, r->published, 0x440) ||
        memcmp(head_block + 0x441, r->published + 0x441, LINK_BLOCK - 0x441) ||
        head_complete != r->complete) {
        memcpy(head_block, r->published, LINK_BLOCK);
        head_complete = r->complete;
        radio.block = head_complete ? head_block : NULL; /* for `keys` and `press` */
        head_seq++;
        head_at_ms = now_ms();
    }
    link_view.commits = r->commits;
    link_view.runs = r->runs;
    link_view.bad = r->bad;
    xSemaphoreGive(lock);
}

static atomic_uint receipt_ms, receipts, polls;
void web_receipt(const struct link_rx *r) {
    atomic_store(&receipts, r->receipts);
    atomic_store(&receipt_ms, now_ms());
}

void web_link_stats(const struct link_rx *r) {
    if (!lock)
        return;
    xSemaphoreTake(lock, portMAX_DELAY);
    atomic_store(&polls, r->polls);
    link_view.stats = r->stats;
    link_view.stats_seen = r->stats_seen;
    stats_at_ms = now_ms();
    if (!(r->stats.flags & 2)) radio.live = 0; /* the grant ended: STATE stops */
    xSemaphoreGive(lock);
}

/* ---- remote head input (remote_in.h) and the Radio API (radio_api.h) ---- */
void web_state(const struct link_rx *r) {
    if (!lock) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    radio_state(&radio, r->state, now_ms());
    xSemaphoreGive(lock);
}
void web_memories(const uint8_t *body, unsigned len) {
    if (!lock) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    radio_memories(&book, body, len, now_ms());
    xSemaphoreGive(lock);
}
void web_record(const uint8_t *body, unsigned len) {
    if (!lock) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    radio_record(&radio, body, len, now_ms());
    xSemaphoreGive(lock);
}
void web_settings(const uint8_t *body, unsigned len) {
    if (!lock) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    radio_settings(&radio, body, len, now_ms());
    xSemaphoreGive(lock);
}
unsigned web_radio(const uint8_t *req, unsigned len, char *out, unsigned size) {
    if (!lock) return radio_error(out, size, "starting");
    xSemaphoreTake(lock, portMAX_DELAY);
    unsigned n = radio_api(&radio, &remote, req, len, out, size, now_ms());
    xSemaphoreGive(lock);
    return n;
}
unsigned web_rin_offer(uint8_t *wire, const uint8_t seq[4], uint32_t now) {
    unsigned n = 0;
    if (!lock) return 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    radio_job_step(&radio, &remote, now);
    if (rin_offerable(&remote, now)) n = rin_offer(wire, seq, &remote, now);
    xSemaphoreGive(lock);
    return n;
}
void web_rin_result(uint16_t id, uint8_t result) {
    if (!lock) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    rin_result(&remote, id, result);
    xSemaphoreGive(lock);
}
static int token_ok(httpd_req_t *r) {
    char tok[64];
    return httpd_req_get_hdr_value_str(r, "X-Token", tok, sizeof tok) == ESP_OK && !strcmp(tok, OTA_TOKEN);
}
/* A browser names the site a request comes from: another site's page must not press keys here. */
static int own_site(httpd_req_t *r) {
    char from[80], host[72];
    if (!httpd_req_get_hdr_value_len(r, "Origin")) return 1; /* not a browser */
    return httpd_req_get_hdr_value_str(r, "Origin", from, sizeof from) == ESP_OK &&
        httpd_req_get_hdr_value_str(r, "Host", host, sizeof host) == ESP_OK && strstr(from, "://") && !strcasecmp(strstr(from, "://") + 3, host);
}
static esp_err_t reply_json(httpd_req_t *r, const char *status, const char *body) {
    if (status) httpd_resp_set_status(r, status);
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_sendstr(r, body);
}

/* ---- phone KISS counters (bridge.c) ---- */
static struct pout phone_view;
static unsigned phone_dropped_view;
void web_phone(const struct pout *o, unsigned dropped) {
    if (!lock)
        return;
    xSemaphoreTake(lock, portMAX_DELAY);
    phone_view = *o;
    phone_dropped_view = dropped;
    xSemaphoreGive(lock);
}

/* ---- HTTP ---- */
extern const char settings_json_start[] asm("_binary_settings_json_start"); /* names for `settings` */
static esp_err_t get_settings(httpd_req_t *r) {
    httpd_resp_set_type(r, "application/json; charset=utf-8");
    return httpd_resp_sendstr(r, settings_json_start);
}
extern const char index_html_start[] asm("_binary_index_html_start");
extern const char index_html_end[] asm("_binary_index_html_end");

static esp_err_t get_index(httpd_req_t *r) {
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-cache");
    return httpd_resp_send(r, index_html_start, index_html_end - index_html_start);
}

static esp_err_t get_frames(httpd_req_t *r) {
    char q[32], v[12];
    uint32_t since = 0;
    if (httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK &&
        httpd_query_key_value(q, "since", v, sizeof v) == ESP_OK)
        since = strtoul(v, NULL, 10);
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    static char buf[2 * MAX_AX + 64]; /* httpd runs one request at a time */
    xSemaphoreTake(lock, portMAX_DELAY);
    uint32_t last = heard->seq;
    snprintf(buf, sizeof buf, "{\"now\":%lu,\"seq\":%lu,\"frames\":[", (unsigned long)now_ms(),
             (unsigned long)last);
    xSemaphoreGive(lock);
    httpd_resp_send_chunk(r, buf, HTTPD_RESP_USE_STRLEN);
    for (int first = 1;; first = 0) {
        const uint8_t *ax = NULL;
        unsigned len = 0;
        uint32_t at = 0;
        xSemaphoreTake(lock, portMAX_DELAY);
        since = heard_next(heard, since, &ax, &len, &at);
        int n = 0;
        if (since && since <= last) {
            n = snprintf(buf, sizeof buf, "%s{\"s\":%lu,\"t\":%lu,\"h\":\"", first ? "" : ",",
                         (unsigned long)since, (unsigned long)at);
            for (unsigned i = 0; i < len; i++)
                n += snprintf(buf + n, sizeof buf - n, "%02x", ax[i]);
            n += snprintf(buf + n, sizeof buf - n, "\"}");
        }
        xSemaphoreGive(lock);
        if (!n) break; /* the rest came in meanwhile: next time */
        httpd_resp_send_chunk(r, buf, n);
    }
    httpd_resp_send_chunk(r, "]}", 2);
    return httpd_resp_send_chunk(r, NULL, 0);
}

static esp_err_t get_status(httpd_req_t *r) {
    const esp_app_desc_t *d = esp_app_get_description();
    const esp_partition_t *run = esp_ota_get_running_partition();
    wifi_ap_record_t ap = {0};
    int rssi = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
    wifi_ps_type_t ps = WIFI_PS_MIN_MODEM;
    esp_wifi_get_ps(&ps);
    esp_ota_img_states_t ost = ESP_OTA_IMG_UNDEFINED;
    esp_ota_get_state_partition(run, &ost);
    const char *os = ost == ESP_OTA_IMG_VALID ? "valid" : ost == ESP_OTA_IMG_PENDING_VERIFY ? "pending"
                   : ost == ESP_OTA_IMG_NEW ? "new" : "undefined";
    uint32_t confirmed = atomic_load(&receipt_ms);
    char buf[2048];
    snprintf(buf, sizeof buf,
             "{\"ota_state\":\"%s\",\"uptime_ms\":%lu,\"frames\":%u,\"ble_subscribed\":%d,\"rssi\":%d,\"ps\":%d,"
             "\"heap\":%lu,\"psram\":%lu,\"partition\":\"%s\",\"version\":\"%s\",\"built\":\"%s %s\","
             "\"idf\":\"%s\",\"ota_ok\":%u,\"ota_fail\":%u,"
             "\"link\":{\"commits\":%lu,\"runs\":%lu,\"bad\":%lu,\"head_seq\":%lu,"
             "\"complete\":%d,\"radio\":{\"seen\":%lu,\"age_ms\":%lu,\"ax_sent\":%lu,\"ax_lost\":%lu,"
             "\"runs\":%lu,\"commits\":%lu,\"refreshes\":%lu,\"wire_lost\":%lu}},"
             "\"return_path\":{\"polls\":%u,\"receipts\":%u,\"age_ms\":%lu},"
             "\"baud\":%u,"
             "\"wifi\":{\"missed\":%u,\"reconnects\":%u,\"heap_low\":%lu},"
             "\"ais\":{\"bursts\":%u,\"read\":%u,\"shown\":%u,\"dropped\":%u},"
             "\"fb\":{\"count\":%lu,\"age_ms\":%lu},"
             "\"phone_kiss\":{\"queued\":%lu,\"offered\":%lu,\"accepted\":%lu,"
             "\"sent\":%lu,\"failed\":%lu,\"rejected\":%lu,\"expired\":%lu,\"dropped\":%u,"
             "\"not_data\":%lu,\"bad_length\":%lu,\"dup\":%lu,\"full\":%lu,"
             "\"last_state\":%u,\"last_result\":%u},"
             "\"remote\":{\"state\":%u,\"id\":%u,\"last_id\":%u,\"last_result\":%u,\"taps\":%lu,"
             "\"keys\":%lu,\"no_target\":%lu,\"applied\":%lu,\"unauthorized\":%lu,\"busy\":%lu,"
             "\"refused\":%lu,\"expired\":%lu,\"granted\":%d}}",
             os, (unsigned long)now_ms(), atomic_load(&frames_total), bridge_subscribed(), rssi, (int)ps,
             (unsigned long)heap_caps_get_free_size(INTERNAL), (unsigned long)heap_caps_get_free_size(PSRAM), run ? run->label : "?", d->version, d->date,
             d->time, d->idf_ver, atomic_load(&ota_ok), atomic_load(&ota_fail),
             (unsigned long)link_view.commits, (unsigned long)link_view.runs, (unsigned long)link_view.bad,
             (unsigned long)head_seq, head_complete,
             (unsigned long)link_view.stats_seen, (unsigned long)(stats_at_ms ? now_ms() - stats_at_ms : 0),
             (unsigned long)link_be32(link_view.stats.ax_sent), (unsigned long)link_be32(link_view.stats.ax_lost),
             (unsigned long)link_be32(link_view.stats.runs), (unsigned long)link_be32(link_view.stats.commits),
             (unsigned long)link_be32(link_view.stats.refreshes), (unsigned long)link_be32(link_view.stats.wire_lost),
             atomic_load(&polls), atomic_load(&receipts),
             (unsigned long)(confirmed ? now_ms() - confirmed : 0),
             LINK_BAUD, watch.misses, watch.reconnects, (unsigned long)heap_caps_get_minimum_free_size(INTERNAL),
             atomic_load(&ais_count[0]), atomic_load(&ais_count[1]), atomic_load(&ais_count[2]), atomic_load(&ais_count[3]),
             (unsigned long)fb_count, (unsigned long)(fb_valid ? now_ms() - fb_at_ms : 0),
             (unsigned long)phone_view.queued, (unsigned long)phone_view.offered,
             (unsigned long)phone_view.accepted, (unsigned long)phone_view.sent,
             (unsigned long)phone_view.failed, (unsigned long)phone_view.rejected,
             (unsigned long)phone_view.expired, phone_dropped_view,
             (unsigned long)phone_view.reasons[PKISS_NOT_DATA],
             (unsigned long)phone_view.reasons[PKISS_BAD_LENGTH],
             (unsigned long)phone_view.reasons[PKISS_DUP], (unsigned long)phone_view.reasons[PKISS_FULL],
             phone_view.last_state, phone_view.last_result,
             remote.state, remote.id, remote.last_id, remote.last_result, (unsigned long)remote.taps,
             (unsigned long)remote.keys, (unsigned long)remote.no_target, (unsigned long)remote.applied,
             (unsigned long)remote.unauthorized, (unsigned long)remote.busy, (unsigned long)remote.refused,
             (unsigned long)remote.expired,
             /* MAIN stats bit1 (link4 rx6+); older modules never set it */
             link_view.stats_seen && (link_view.stats.flags & 2) ? 1 : 0);
    httpd_resp_set_type(r, "application/json");
    return httpd_resp_sendstr(r, buf);
}

static void reboot_task(void *arg) {
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
}

static esp_err_t ota_reject(httpd_req_t *r, const char *status, const char *why) {
    atomic_fetch_add(&ota_fail, 1);
    printf("OTA rejected: %s\n", why);
    httpd_resp_set_status(r, status);
    return httpd_resp_sendstr(r, why);
}

static esp_err_t post_ota(httpd_req_t *r) {
    char tok[64];
    if (httpd_req_get_hdr_value_str(r, "X-Token", tok, sizeof tok) != ESP_OK ||
        strcmp(tok, OTA_TOKEN))
        return ota_reject(r, "403 Forbidden", "bad token\n");
    const esp_partition_t *to = esp_ota_get_next_update_partition(NULL);
    if (!to || r->content_len < 1024 || r->content_len > to->size)
        return ota_reject(r, "400 Bad Request", "bad length\n");
    static char buf[4096];
    esp_ota_handle_t h = 0;
    size_t got = 0;
    int checked = 0;
    while (got < r->content_len) {
        int n = httpd_req_recv(r, buf, sizeof buf);
        if (n == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (n <= 0) {
            if (h)
                esp_ota_abort(h);
            return ota_reject(r, "400 Bad Request", "receive failed\n");
        }
        if (!checked) {
            /* Refuse anything that is not this project before touching flash. */
            const size_t at = sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t);
            if (n < (int)(at + sizeof(esp_app_desc_t)))
                return ota_reject(r, "400 Bad Request", "short first chunk\n");
            const esp_app_desc_t *nd = (const esp_app_desc_t *)(buf + at);
            if (nd->magic_word != ESP_APP_DESC_MAGIC_WORD ||
                strcmp(nd->project_name, esp_app_get_description()->project_name))
                return ota_reject(r, "400 Bad Request", "not a xiao_kiss image\n");
            if (esp_ota_begin(to, OTA_WITH_SEQUENTIAL_WRITES, &h) != ESP_OK)
                return ota_reject(r, "500 Internal Server Error", "ota begin failed\n");
            printf("OTA -> %s, %u bytes, version %s\n", to->label, (unsigned)r->content_len,
                   nd->version);
            checked = 1;
        }
        if (esp_ota_write(h, buf, n) != ESP_OK) {
            esp_ota_abort(h);
            return ota_reject(r, "500 Internal Server Error", "flash write failed\n");
        }
        got += n;
        wifi_watch_alive(&watch); /* never restart during an update */
    }
    if (esp_ota_end(h) != ESP_OK) /* validates the image (and its SHA-256) */
        return ota_reject(r, "400 Bad Request", "image did not validate\n");
    if (esp_ota_set_boot_partition(to) != ESP_OK)
        return ota_reject(r, "500 Internal Server Error", "set boot failed\n");
    atomic_fetch_add(&ota_ok, 1);
    httpd_resp_sendstr(r, "ok, rebooting into new image\n");
    xTaskCreate(reboot_task, "reboot", 2048, NULL, 5, NULL);
    return ESP_OK;
}

static uint32_t query_u32(httpd_req_t *r, const char *key, uint32_t dflt) {
    char q[128], v[12];
    if (httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK &&
        httpd_query_key_value(q, key, v, sizeof v) == ESP_OK)
        return strtoul(v, NULL, 10);
    return dflt;
}

extern const char apps_html_start[] asm("_binary_apps_html_start");

static esp_err_t get_apps(httpd_req_t *r) {
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    return httpd_resp_sendstr(r, apps_html_start);
}

void web_app_snapshot(struct app_feed *feed) {
    memset(feed, 0, sizeof *feed);
    if (!lock) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    feed->now = now_ms();
    feed->stats_seen = link_view.stats_seen;
    feed->stats_age = feed->now - stats_at_ms;
    feed->lost = link_be32(link_view.stats.ax_lost);
    for (unsigned i = 0; i < HEARD_FRAMES && i < heard->frames; ++i) {
        const struct heard_slot *p = &heard->ring[(heard->frames - 1 - i) % HEARD_FRAMES];
        unsigned age = (feed->now - p->at_ms) / 60000;
        if (age < APP_BINS)
            feed->bins[age]++;
        if (i < APP_ROWS) {
            struct app_packet *row = &feed->rows[feed->count++];
            row->seq = p->seq;
            row->at = p->at_ms;
            row->len = p->len;
            memcpy(row->data, p->ax, p->len < sizeof row->data ? p->len : sizeof row->data);
        }
    }
    xSemaphoreGive(lock);
    feed->total = atomic_load(&frames_total);
    feed->baud = LINK_BAUD;
    feed->ble = bridge_subscribed();
}

/* HTTP handlers run serially on one task. Snapshot under the ring lock,
 * then render and send unlocked. No remote-input requests or radio writes. */
static esp_err_t get_app_frame(httpd_req_t *r) {
    static struct app_feed feed;
    static uint8_t pixels[APP_BYTES];
    struct app_state s = {query_u32(r, "a", 0), query_u32(r, "c", 0), query_u32(r, "d", 0),
                          query_u32(r, "n", 0)};
    web_app_snapshot(&feed);
    app_frame(pixels, &s, &feed, query_u32(r, "k", 0), query_u32(r, "x", 320), query_u32(r, "y", 128));
    char nav[48];
    snprintf(nav, sizeof nav, "%lu,%lu,%lu,%lu", (unsigned long)s.app, (unsigned long)s.cursor,
             (unsigned long)s.detail, (unsigned long)s.newest);
    httpd_resp_set_hdr(r, "X-App-State", nav);
    httpd_resp_set_hdr(r, "X-App-Source", "XIAO");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_set_type(r, "application/octet-stream");
    return httpd_resp_send(r, (const char *)pixels, sizeof pixels);
}

/* GET /api/head?since=SEQ: the last committed display block, if newer than SEQ. */
static esp_err_t get_head(httpd_req_t *r) {
    uint32_t since = query_u32(r, "since", UINT32_MAX);
    static char buf[2 * LINK_BLOCK + 128];
    xSemaphoreTake(lock, portMAX_DELAY);
    int n = snprintf(buf, sizeof buf, "{\"seq\":%lu,\"age_ms\":%lu,\"complete\":%d",
                     (unsigned long)head_seq, (unsigned long)(now_ms() - head_at_ms), head_complete);
    if (since != head_seq && head_seq) {
        n += snprintf(buf + n, sizeof buf - n, ",\"block\":\"");
        for (unsigned i = 0; i < LINK_BLOCK; i++)
            n += snprintf(buf + n, sizeof buf - n, "%02x", head_block[i]);
        n += snprintf(buf + n, sizeof buf - n, "\"");
    }
    xSemaphoreGive(lock);
    n += snprintf(buf + n, sizeof buf - n, "}");
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_send(r, buf, n);
}

/* POST /api/head/fb (X-Token, X-Seq): the renderer's framebuffer for block SEQ. */
static esp_err_t post_fb(httpd_req_t *r) {
    char tok[64], seq[12];
    if (httpd_req_get_hdr_value_str(r, "X-Token", tok, sizeof tok) != ESP_OK || strcmp(tok, OTA_TOKEN)) {
        httpd_resp_set_status(r, "403 Forbidden");
        return httpd_resp_sendstr(r, "bad token\n");
    }
    if (r->content_len != FB_BYTES) {
        httpd_resp_set_status(r, "400 Bad Request");
        return httpd_resp_sendstr(r, "framebuffer must be 5120 bytes\n");
    }
    static uint8_t in[FB_BYTES];
    size_t got = 0;
    while (got < FB_BYTES) {
        int n = httpd_req_recv(r, (char *)in + got, FB_BYTES - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (n <= 0)
            return ESP_FAIL;
        got += n;
    }
    uint32_t s = httpd_req_get_hdr_value_str(r, "X-Seq", seq, sizeof seq) == ESP_OK ? strtoul(seq, NULL, 10) : 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    memcpy(fb, in, FB_BYTES);
    fb_seq = s;
    fb_count++;
    fb_at_ms = now_ms();
    fb_valid = 1;
    xSemaphoreGive(lock);
    return httpd_resp_sendstr(r, "ok\n");
}

/* GET /api/head/fb?since=COUNT: raw 5120-byte framebuffer, or 204 if unchanged. */
static esp_err_t get_fb(httpd_req_t *r) {
    uint32_t since = query_u32(r, "since", UINT32_MAX);
    static uint8_t out[FB_BYTES];
    char h1[12], h2[12], h3[12], h4[12];
    xSemaphoreTake(lock, portMAX_DELAY);
    int have = fb_valid && since != fb_count;
    if (have)
        memcpy(out, fb, FB_BYTES);
    snprintf(h1, sizeof h1, "%lu", (unsigned long)fb_count);
    snprintf(h2, sizeof h2, "%lu", (unsigned long)(fb_valid ? now_ms() - fb_at_ms : 0));
    snprintf(h3, sizeof h3, "%lu", (unsigned long)(head_seq ? now_ms() - head_at_ms : 0));
    snprintf(h4, sizeof h4, "%lu", (unsigned long)(head_seq - fb_seq));
    xSemaphoreGive(lock);
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_set_hdr(r, "X-Fb", h1);
    httpd_resp_set_hdr(r, "X-Fb-Age", h2);
    httpd_resp_set_hdr(r, "X-Block-Age", h3);
    httpd_resp_set_hdr(r, "X-Behind", h4);
    if (!have) {
        httpd_resp_set_status(r, "204 No Content");
        return httpd_resp_send(r, NULL, 0);
    }
    httpd_resp_set_type(r, "application/octet-stream");
    return httpd_resp_send(r, (const char *)out, FB_BYTES);
}

/* POST /api/touch?x=&y= : a tap on the 320x128 head screen (the radio decides). */
static esp_err_t post_touch(httpd_req_t *r) {
    if (!own_site(r)) return reply_json(r, "403 Forbidden", "{\"error\":\"origin\"}");
    uint32_t x = query_u32(r, "x", UINT32_MAX), y = query_u32(r, "y", UINT32_MAX);
    char buf[48];
    if (x >= 320 || y >= 128) return reply_json(r, "400 Bad Request", "{\"error\":\"x<320, y<128\"}");
    xSemaphoreTake(lock, portMAX_DELAY);
    uint16_t id = rin_tap(&remote, (uint16_t)x, (uint16_t)y, now_ms());
    xSemaphoreGive(lock);
    snprintf(buf, sizeof buf, "{\"id\":%u}", id);
    return reply_json(r, 0, buf);
}
/* POST /api/key?k=menu|home|dr|quick : hard keys, sent as the head does,
 * [class of the screen shown, key]. The class comes from the mirrored block. */
#define SCREEN_CLASS 0x55
static esp_err_t post_key(httpd_req_t *r) {
    if (!own_site(r)) return reply_json(r, "403 Forbidden", "{\"error\":\"origin\"}");
    char q[32], v[12], buf[48];
    uint8_t code = 0;
    if (httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK && httpd_query_key_value(q, "k", v, sizeof v) == ESP_OK)
        code = !strcmp(v, "menu") ? 0x01 : !strcmp(v, "home") ? 0x02 : !strcmp(v, "dr") ? 0x03 :
               !strcmp(v, "quick") ? 0x04 : 0;
    if (!code) return reply_json(r, "400 Bad Request", "{\"error\":\"k=menu|home|dr|quick\"}");
    xSemaphoreTake(lock, portMAX_DELAY);
    uint8_t cls = head_block[SCREEN_CLASS];
    if (!cls || cls >= 0x20) {
        xSemaphoreGive(lock);
        return reply_json(r, "409 Conflict", "{\"error\":\"no screen yet\"}");
    }
    uint16_t id = rin_key_on(&remote, cls, code, now_ms());
    xSemaphoreGive(lock);
    snprintf(buf, sizeof buf, "{\"id\":%u}", id);
    return reply_json(r, 0, buf);
}
static esp_err_t get_radio(httpd_req_t *r) {
    char buf[RADIO_REPLY_MAX];
    web_radio((const uint8_t *)"status", 6, buf, sizeof buf);
    return reply_json(r, 0, buf);
}
/* The X-Radio header makes a browser ask first (CORS), so another web site
 * cannot turn the knobs through someone's browser. */
static esp_err_t post_radio(httpd_req_t *r) {
    char q[RADIO_REQ_MAX + 2], buf[RADIO_REPLY_MAX];
    if (!httpd_req_get_hdr_value_len(r, "X-Radio") || !r->content_len || r->content_len >= sizeof q) {
        radio_error(buf, sizeof buf, "bad_request");
        return reply_json(r, "400 Bad Request", buf);
    }
    size_t got = 0;
    while (got < r->content_len) {
        int n = httpd_req_recv(r, q + got, r->content_len - got);
        if (n <= 0) return ESP_FAIL;
        got += n;
    }
    web_radio((const uint8_t *)q, got, buf, sizeof buf);
    return reply_json(r, 0, buf);
}
/* GET /api/touch/pending (X-Token): the tap waiting for the renderer to decode. */
static esp_err_t get_touch_pending(httpd_req_t *r) {
    char buf[64];
    if (!token_ok(r)) return reply_json(r, "403 Forbidden", "{\"error\":\"token\"}");
    xSemaphoreTake(lock, portMAX_DELAY);
    rin_expire(&remote, now_ms());
    int has = remote.state == RIN_DECODE;
    snprintf(buf, sizeof buf, "{\"id\":%u,\"x\":%u,\"y\":%u}", remote.id, remote.x, remote.y);
    xSemaphoreGive(lock);
    if (!has) { httpd_resp_set_status(r, "204 No Content"); return httpd_resp_send(r, NULL, 0); }
    return reply_json(r, 0, buf);
}
/* POST /api/input?id=&cls=&code= (X-Token): the head firmware's decode of that tap. */
static esp_err_t post_input(httpd_req_t *r) {
    if (!token_ok(r)) return reply_json(r, "403 Forbidden", "{\"error\":\"token\"}");
    uint32_t id = query_u32(r, "id", 0), cls = query_u32(r, "cls", 0), code = query_u32(r, "code", 0);
    xSemaphoreTake(lock, portMAX_DELAY);
    if (cls <= 0xff && code <= 0xff && !radio_touch_allowed(&radio, (uint8_t)cls, (uint8_t)code))
        cls = code = 0; /* a soft key that can transmit or write a memory: as a tap on nothing */
    int ok = id <= 0xffff && cls <= 0xff && code <= 0xff &&
             rin_decoded(&remote, (uint16_t)id, (uint8_t)cls, (uint8_t)code, now_ms());
    xSemaphoreGive(lock);
    return reply_json(r, ok ? 0 : "409 Conflict", ok ? "{\"ok\":1}" : "{\"error\":\"stale\"}");
}

static void start_http(void) {
    static httpd_handle_t srv;
    if (srv)
        return;
    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    c.stack_size = 8192;
    c.recv_wait_timeout = 10;
    c.max_uri_handlers = 18;
    if (httpd_start(&srv, &c) != ESP_OK) {
        printf("httpd start failed\n");
        return;
    }
    const httpd_uri_t uris[] = {
        {.uri = "/apps", .method = HTTP_GET, .handler = get_apps},
        {.uri = "/api/apps", .method = HTTP_GET, .handler = get_app_frame},
        {.uri = "/", .method = HTTP_GET, .handler = get_index},
        {.uri = "/api/frames", .method = HTTP_GET, .handler = get_frames},
        {.uri = "/api/status", .method = HTTP_GET, .handler = get_status},
        {.uri = "/api/ota", .method = HTTP_POST, .handler = post_ota},
        {.uri = "/api/head", .method = HTTP_GET, .handler = get_head},
        {.uri = "/api/head/fb", .method = HTTP_POST, .handler = post_fb},
        {.uri = "/api/head/fb", .method = HTTP_GET, .handler = get_fb},
        {.uri = "/api/touch", .method = HTTP_POST, .handler = post_touch},
        {.uri = "/api/touch/pending", .method = HTTP_GET, .handler = get_touch_pending},
        {.uri = "/api/input", .method = HTTP_POST, .handler = post_input},
        {.uri = "/api/radio", .method = HTTP_GET, .handler = get_radio},
        {.uri = "/api/radio", .method = HTTP_POST, .handler = post_radio},
        {.uri = "/api/key", .method = HTTP_POST, .handler = post_key},
        {.uri = "/settings.json", .method = HTTP_GET, .handler = get_settings},
    };
    for (unsigned i = 0; i < sizeof uris / sizeof *uris; i++)
        httpd_register_uri_handler(srv, &uris[i]);
    /* We can be reached and re-flashed: this image is good enough to keep. */
    esp_ota_img_states_t st;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK &&
        st == ESP_OTA_IMG_PENDING_VERIFY) {
        esp_ota_mark_app_valid_cancel_rollback();
        printf("OTA image marked valid\n");
    }
}

/* ---- Wi-Fi ---- */
static void ping_answer(esp_ping_handle_t h, void *arg) { wifi_watch_answer(&watch); }
static void ping_missed(esp_ping_handle_t h, void *arg) {
    switch (wifi_watch_miss(&watch)) {
    case WATCH_DO_RECONNECT:
        if (!atomic_load(&connected)) break; /* already trying */
        printf("Wi-Fi: the router is silent, reconnecting\n");
        esp_wifi_disconnect(); /* on_event connects again */
        break;
    case WATCH_DO_RESTART:
        printf("Wi-Fi: still silent, restarting\n");
        esp_restart();
    }
}
static void watch_router(const esp_ip4_addr_t *router) {
    static esp_ping_handle_t ping;
    static uint32_t at;
    if (ping && at == router->addr) return;
    if (ping) { esp_ping_stop(ping); esp_ping_delete_session(ping); ping = NULL; }
    esp_ping_config_t c = ESP_PING_DEFAULT_CONFIG();
    const esp_ping_callbacks_t cb = {.on_ping_success = ping_answer, .on_ping_timeout = ping_missed};
    c.count = ESP_PING_COUNT_INFINITE;
    c.interval_ms = WATCH_EVERY_S * 1000;
    c.timeout_ms = 3000;
    c.target_addr.type = IPADDR_TYPE_V4;
    c.target_addr.u_addr.ip4.addr = router->addr;
    if (esp_ping_new_session(&c, &cb, &ping) == ESP_OK) { at = router->addr; esp_ping_start(ping); }
}
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        atomic_store(&connected, 0);
        vTaskDelay(pdMS_TO_TICKS(2000)); /* event task; a short back-off is fine */
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        printf("Wi-Fi up: http://" IPSTR "/\n", IP2STR(&e->ip_info.ip));
        atomic_store(&connected, 1);
        start_http();
        watch_router(&e->ip_info.gw);
    }
}

/* MENU > Modchip on the radio shows where this page is and what build runs. */
void web_identity(uint8_t ip[4], const char **build) {
    esp_netif_ip_info_t info = {0};
    memset(ip, 0, 4);
    if (sta && atomic_load(&connected) && esp_netif_get_ip_info(sta, &info) == ESP_OK)
        memcpy(ip, &info.ip.addr, 4);   /* lwIP keeps it in network order: a.b.c.d */
    *build = esp_app_get_description()->version;
}

void web_start(void) {
    heard = heap_caps_calloc_prefer(1, sizeof *heard, 2, PSRAM, INTERNAL);
    ESP_ERROR_CHECK(heard ? ESP_OK : ESP_ERR_NO_MEM);
    lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    sta = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(sta, "id5100");
    if (mdns_init() == ESP_OK && mdns_hostname_set("id5100") == ESP_OK) /* http://id5100.local, whatever the address */
        mdns_service_add("ID-5100", "_http", "_tcp", 80, NULL, 0);
    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&ic));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));
    wifi_config_t wc = {.sta = {.ssid = WIFI_SSID,
                                .password = WIFI_PSK,
                                .threshold.authmode = WIFI_AUTH_WPA2_PSK,
                                .scan_method = WIFI_ALL_CHANNEL_SCAN,
                                .sort_method = WIFI_CONNECT_AP_BY_SIGNAL}};
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    /* Default modem sleep wakes per beacon: every HTTP round trip waited
     * 12-56 ms and a remote tap paid that several times. The XIAO runs on
     * radio power, so stay awake; BLE coexistence may refuse it (status "ps"). */
    esp_err_t ps = esp_wifi_set_ps(WIFI_PS_NONE);
    printf("Wi-Fi power save off: %s\n", esp_err_to_name(ps));
}
