#include "modchip.h"
#include "../platform/plat.h"

struct line { char c[PAGE_COLS + 1]; unsigned n; };
static void put(struct line *l, const char *s) { while (*s && l->n < PAGE_COLS) l->c[l->n++] = *s++; }
static void num(struct line *l, uint32_t v)
{
    char d[10];
    unsigned k = 0;
    do { d[k++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (k && l->n < PAGE_COLS) l->c[l->n++] = d[--k];
}
static void minutes(struct line *l, uint32_t s)
{
    num(l, (s + 59u) / 60u);
    put(l, " min");
}
/* "> Label ........ value": value right-aligned to the last column. */
static void row(uint8_t *page, unsigned n, unsigned selected, const char *label, const struct line *value)
{
    uint8_t *r = page + PAGE_HDR + PAGE_COLS * n;
    unsigned i = 0, at;
    for (; i < PAGE_COLS; ++i) r[i] = ' ';
    if (selected) r[0] = '>';
    for (i = 2; *label && i < PAGE_COLS; ++i) r[i] = (uint8_t)*label++;
    at = value->n < PAGE_COLS ? PAGE_COLS - value->n : 0u;
    if (at < i + 1u) at = i + 1u;
    for (i = 0; i < value->n && at + i < PAGE_COLS; ++i) r[at + i] = (uint8_t)value->c[i];
}

void modchip_render(const struct modchip_page *s, const struct modchip_view *v, uint8_t *page)
{
    struct line l;
    unsigned i, apps = v->apps != MODCHIP_NO_APPS, at = 2;
    uint8_t *title = page + PAGE_HDR;
    static const char name[] = "Modchip";
    for (i = 0; i < PAGE_COLS; ++i) title[i] = i < sizeof name - 1u ? (uint8_t)name[i] : ' ';

    if (apps) {
        l.n = 0;
        put(&l, v->apps == MODCHIP_APPS_BUSY ? "Busy" : "Open");
        row(page, at++, s->selected == MODCHIP_APPS, "Apps", &l);
    }
    l.n = 0;
    if (v->link == MODCHIP_NO_MODULE) put(&l, "--");
    else if (v->grant_s) minutes(&l, v->grant_s);
    else put(&l, "Off");
    row(page, at++, s->selected == MODCHIP_REMOTE, "Remote control", &l);

    l.n = 0;
    if (!v->messaging) put(&l, "n/a");
    else if (v->msg_s) minutes(&l, v->msg_s);
    else put(&l, "Off");
    row(page, at++, s->selected == MODCHIP_MESSAGES, "Phone messages", &l);

    l.n = 0;
    put(&l, v->link == MODCHIP_NO_MODULE ? "No module" : v->link == MODCHIP_153600 ? "153,600" :
        v->link == MODCHIP_9600 ? "9,600" : "Quiet");
    if (apps && v->info && v->build[0]) { put(&l, " "); put(&l, v->build); } /* no room for its own row */
    row(page, at++, 0, "Link", &l);

    l.n = 0;
    if (v->link == MODCHIP_NO_MODULE) {
        put(&l, "--");
    } else if (!v->heard) {
        put(&l, v->searching ? "Searching..." : "No device found");
    } else if (v->info && (v->ip[0] | v->ip[1] | v->ip[2] | v->ip[3])) {
        for (i = 0; i < 4; ++i) { if (i) put(&l, "."); num(&l, v->ip[i]); }
    } else if (v->info) {
        put(&l, "No Wi-Fi");
    } else {
        put(&l, "Heard ");
        if (v->heard_s < 120u) { num(&l, v->heard_s); put(&l, "s ago"); }
        else { num(&l, v->heard_s / 60u); put(&l, "m ago"); }
    }
    row(page, at++, 0, "XIAO", &l);
    if (apps) return;

    l.n = 0;
    put(&l, v->info && v->build[0] ? v->build : "--");
    row(page, 6, 0, "XIAO build", &l);
}

unsigned modchip_key(struct modchip_page *s, const struct modchip_view *v, unsigned key)
{
    if (key == MODCHIP_UP || key == MODCHIP_DOWN) {
        /* Drawn order: Apps (if any), Remote, Messages. */
        unsigned n = v->apps != MODCHIP_NO_APPS ? 3u : 2u;
        unsigned at = s->selected < n ? s->selected : MODCHIP_REMOTE;
        s->selected = (uint8_t)((at + (key == MODCHIP_DOWN ? 1u : n - 1u)) % n);
        return MODCHIP_NONE;
    }
    if (key != MODCHIP_OK) return MODCHIP_NONE;
    if (s->selected == MODCHIP_APPS) return v->apps == MODCHIP_APPS_READY ? MODCHIP_LAUNCH : MODCHIP_NONE;
    if (s->selected == MODCHIP_REMOTE) {
        if (v->link == MODCHIP_NO_MODULE) return MODCHIP_NONE;
        return v->grant_s ? MODCHIP_REVOKE : MODCHIP_GRANT;
    }
    if (!v->messaging) return MODCHIP_NONE;
    return v->msg_s ? MODCHIP_MSG_OFF : MODCHIP_MSG_ON;
}
