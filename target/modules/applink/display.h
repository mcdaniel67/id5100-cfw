/* Duplex link0 display. QUICK opens a bounded session
 * on stock Version. Never write key RAM, grant remote access or request TX. */
#include <stddef.h>
#include "../../service/runner.h"
#include "../../ui/aprs_target.h"
#include "../../ui/fbz.h"
#include "../../../hardware/xiao-kiss/main/app_link.h"

#define APP_MARK BLK(FBZ_MARK_AT)
#define APP_DIRTY R(0x12423)
#ifdef MODULE_HOST_TEST
void host_display(unsigned offset, const uint8_t *data, unsigned len);
#define APP_SEND host_display
#else
#define APP_SEND ((void (*)(uint32_t, const uint8_t *, uint32_t))0xfff8fae3u)
#endif
enum { APP_WAIT, APP_RUNNING, APP_STOPPED };
static struct {
    uint32_t started, progress, last, updates, sent;
    uint16_t pos, start, end;
    uint8_t state, initial, marked, pending, pressed, event, len;
    uint8_t data[APP_TOKENS];
#ifdef LINK_FAST
    uint32_t offer_at;
    uint8_t offers;
#endif
} app_panel;
typedef char app_state_offset[offsetof(__typeof__(app_panel), state) == 26 ? 1 : -1];

/* Keep the low RAM address opaque to GCC's null-page analysis. */
static __attribute__((noipa)) uint8_t panel_read(unsigned addr) { return R(addr); }
/* Version, or MENU > Modchip: both class 1D and drawn by our page hook. */
#define MODCHIP_PAGE 0x24
static int version_page(void) {
    return R(0x13983) == 0 && (R(0x13984) == 0x56 || R(0x13984) == MODCHIP_PAGE) && panel_read(0xce9) == 0x1d &&
           L(APRS_UI_ADDR) == APRS_UI_MAGIC &&
           !R(APRS_UI_ADDR + offsetof(struct aprs_ui_state, owned)) &&
           !R(APRS_UI_ADDR + offsetof(struct aprs_ui_state, pending_open));
}

static int panel_allowed(void) {
#ifdef LINK_FAST
    /* A session reuses a fast link whose XIAO sends unpaced replies. A paced
     * one (an older XIAO) excludes apps. */
    if (((fast.on || fast.due || fast.offered) && !ring.burst) || link_mode != QUIET ||
        remote_active() || remote_grant || msg_authorized())
        return 0;
#endif
    /* Framebuffer mode: head 1.30 and later ("130000" is 1.30-000). */
    return R(0x12038) == '1' && R(0x12039) >= '3' && R(0x12039) <= '9' && R(0x1203b) == '0' &&
           R(0x1203c) == '0' && R(0x1203d) == '0' && L(BEACON_STATUS_ADDR) == BEACON_STATUS_MAGIC &&
           R(BEACON_STATUS_ADDR + 52) == 0 && R(BEACON_STATUS_ADDR + 53) == BEACON_STATUS_TIMED_REV &&
           !L(BEACON_STATUS_ADDR + 8) && !R(BEACON_STATUS_ADDR + 28) && !R(BEACON_STATUS_ADDR + 29) &&
           !(R(0x12422) & 128) && !R(0x11fdd);
}

/* About rebuilds the entire ADL record, including its unused final byte.
 * page_wrap calls this after integrated_page. Only reclaim unused space. */
static void panel_page(uint8_t *buf, struct overlay *o) {
    (void)buf;
    (void)o;
    if (app_panel.state == APP_RUNNING && app_panel.marked && version_page() && panel_allowed() &&
        !APP_MARK && panel_read(BLOCK_ADDR+0x340) == 'A' &&
        panel_read(BLOCK_ADDR+0x341) == 'D' && panel_read(BLOCK_ADDR+0x345) < 248)
        APP_MARK = FBZ_MARK;
}

/* Recheck the FBZ grammar and decoder budget here. The peer can supply
 * pixels only. Initial sync must overwrite every byte of the old screen. */
static unsigned panel_end(const uint8_t *b, unsigned n, unsigned pos) {
    unsigned cost = 20;
    for (unsigned i = 0; i < n;) {
        unsigned t = b[i++];
        if (t < 128) {
            if (app_panel.initial)
                return 0;
            pos += t + 1;
            cost += 8;
        } else if (t < 192) {
            unsigned len = t - 127;
            i += len;
            pos += len;
            cost += 13 + 4 * len;
        } else if (t <= 252) {
            i++;
            pos += t - 191;
            cost += 13 + 3 * (t - 191);
        } else
            return 0;
        if (i > n || pos > FBZ_BYTES || cost > FBZ_COST)
            return 0;
    }
    return pos;
}

static void panel_receive(const uint8_t *b, unsigned len) {
    if (!app_panel.pending || len < APP_HEADER || len > APP_HEADER + APP_TOKENS || b[0] != APP_LINK ||
        b[1] != APP_REPLY || !reply_ok(b, 1800))
        return;
    unsigned start = 256u * b[6] + b[7], n = len - APP_HEADER;
    if (!n) {
        if (start || app_panel.initial || app_panel.pos)
            return;
        app_panel.last = k.passes;
    } else {
        if (start < app_panel.pos || (app_panel.initial && start != app_panel.pos))
            return;
        unsigned end = panel_end(b + APP_HEADER, n, start);
        if (!end)
            return;
        app_panel.start = start;
        app_panel.end = end;
        for (unsigned i = 0; i < n; i++)
            app_panel.data[i] = b[APP_HEADER + i];
        app_panel.len = n;
    }
    app_panel.progress = k.passes;
    app_panel.pending = peer.pending = 0;
    peer.accepted++;
#ifdef LINK_FAST
    fast.last_ok = k.passes;
#endif
}

#ifdef LINK_FAST
/* Before the first poll: ask for 153,600 with unpaced replies. A XIAO without
 * burst support stays silent, and the session continues at 9600. Nothing of
 * the session is sent until the rate is settled, so no input is repeated.
 * Returns an offer frame's length, 0 to wait, or -1 when polls may flow. */
#define APP_OFFERS 3u
#define APP_OFFER_EVERY 200u /* ~0.18 s; an answer takes ~50 ms */
static int panel_rate(void) {
    if (fast.on)
        return k.passes - ring.began < BURST_SETTLE ? 0 : -1;
    if (app_panel.offers > APP_OFFERS)
        return -1;
    if (fast.offered && !app_panel.offers) { /* the page's own offer is in flight */
        app_panel.offers = 1;
        app_panel.offer_at = peer.last;
    }
    if (fast.due || (app_panel.offers && k.passes - app_panel.offer_at < APP_OFFER_EVERY))
        return 0;
    if (app_panel.offers == APP_OFFERS || !dtc_free()) {
        app_panel.offers = APP_OFFERS + 1;
        fast.unanswered += fast.offered;
        fast.offered = ring.burst = peer.pending = 0;
        return -1;
    }
    app_panel.offers++;
    app_panel.offer_at = peer.last = k.passes;
    peer.pending = fast.offered = ring.burst = 1;
    put32(peer.seq, k.passes);
    uint8_t o[] = {LINK_CAPS_OFFER, peer.seq[0], peer.seq[1], peer.seq[2], peer.seq[3], LINK_CAPS_BURST};
    return (int)encode_typed(WIRE, LINK_T_CAPS, o, sizeof o, 0, 0);
}
#endif

static unsigned panel_poll(void) {
    if (app_panel.state != APP_RUNNING || app_panel.pending || app_panel.len ||
        (!app_panel.pos && !app_panel.event && k.passes - app_panel.last < 400))
        return 0;
#ifdef LINK_FAST
    int rate = panel_rate();
    if (rate >= 0)
        return (unsigned)rate;
#endif
    peer.last = k.passes;
    peer.pending = app_panel.pending = 1;
    put32(peer.seq, k.passes);
    uint8_t h[] = {
        APP_POLL,    peer.seq[0],        peer.seq[1],   peer.seq[2],
        peer.seq[3], app_panel.pos >> 8, app_panel.pos, app_panel.pos ? TICK : app_panel.event};
    if (!app_panel.pos)
        app_panel.event = TICK;
    return encode_typed(WIRE, APP_LINK, h, sizeof h, 0, 0);
}

static void panel_start(void) {
    app_panel.state = APP_RUNNING;
    app_panel.started = app_panel.progress = k.passes;
    app_panel.pos = app_panel.len = 0;
    app_panel.event = APP_RESET;
    app_panel.initial = app_panel.pressed = 1;
#ifdef LINK_FAST
    app_panel.offers = 0;
#endif
}

static void panel_step(void);
static void panel_tick(void) {
#ifdef LINK_COMPANION
    /* The Modchip page launches through its Apps row, never on a bare QUICK:
     * that key also switches the page's other rows. */
    int launch = COMP->launch == 1 && k.passes > 1;
    COMP->launch = 0;
    if (launch && app_panel.state != APP_RUNNING && R(0x13984) == MODCHIP_PAGE &&
        version_page() && panel_allowed() && !APP_MARK)
        panel_start();
#endif
    panel_step();
#ifdef LINK_COMPANION
    COMP->apps = app_panel.state == APP_RUNNING ? LINK_COMP_APPS_RUNNING
                 : panel_allowed()              ? LINK_COMP_APPS_READY
                                                : LINK_COMP_APPS_BUSY;
#endif
}

static void panel_step(void) {
    unsigned cls = R(0x12046), key = R(0x12047), detail = R(0x12048);
    int released = !cls && !key && !detail;
    if (app_panel.state != APP_RUNNING) {
        /* Require an idle sample on Version before a fresh local QUICK. */
        if (!version_page() || !panel_allowed() || APP_MARK) {
            app_panel.state = APP_STOPPED;
            return;
        }
        if (released) {
            app_panel.state = APP_WAIT;
            return;
        }
        int ready = app_panel.state == APP_WAIT;
        app_panel.state = APP_STOPPED;
        if (!k.passes || k.passes == 1 || !ready || cls != 0x1d || key != 4 || detail ||
            R(0x13984) == MODCHIP_PAGE)
            return;
        panel_start();
    }
    if (!version_page() || !panel_allowed() || k.passes - app_panel.started > 67800u ||
        k.passes - app_panel.progress > 2260u || APP_MARK != (app_panel.marked ? FBZ_MARK : 0)) {
        if (app_panel.marked && APP_MARK == FBZ_MARK) {
            APP_MARK = 0;
            APP_DIRTY |= 1;
        }
        app_panel.marked = 0;
        app_panel.state = APP_STOPPED;
        app_panel.pending = peer.pending = 0;
#ifdef LINK_FAST
        if (!fast.on) /* an offer in flight dies with its session */
            fast.offered = fast.due = ring.burst = 0;
#endif
        return;
    }
    /* Observe only. The physical Back key remains stock and exits Version. */
    if (released)
        app_panel.pressed = 0;
    else if (!app_panel.pressed) {
        app_panel.pressed = 1;
        if (!app_panel.initial && !app_panel.event && cls == 0x1d && !detail)
            app_panel.event = key == 6    ? PREV
                              : key == 7  ? NEXT
                              : key == 4  ? SELECT
                              : key == 12 ? BACK
                                          : TICK;
    }
    if (!app_panel.len || (R(0x1207a) & 0xf3) || (APP_DIRTY & 1))
        return;
    if (!app_panel.marked) {
        APP_MARK = FBZ_MARK;
        APP_DIRTY |= 1;
        app_panel.marked = 1;
        return;
    }
    APP_SEND(FBZ_LINK + app_panel.start, app_panel.data, app_panel.len);
    app_panel.sent++;
    app_panel.progress = k.passes;
    app_panel.len = 0;
    app_panel.pos = app_panel.end;
    if (app_panel.pos == FBZ_BYTES) {
        app_panel.updates++;
        app_panel.initial = 0;
        app_panel.pos = 0;
        app_panel.last = k.passes;
    }
}
