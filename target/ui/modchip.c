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

static void age(struct line *l, uint32_t seconds)
{
    if (seconds < 120u) { num(l, seconds); put(l, "s ago"); }
    else { num(l, seconds / 60u); put(l, "m ago"); }
}

void modchip_render(const struct modchip_page *s, const struct modchip_view *v, uint8_t *page)
{
    struct line l;
    unsigned i, at = 2;
    uint8_t *title = page + PAGE_HDR;
    const char *name = "Modchip";
    if (s->details) name = v->diagnostics ? "Link details" : "Link stats unavailable";
    else if (v->store == MODCHIP_STORING) name = v->always ? "Saving Always..." : "Saving Off...";
    else if (v->store == MODCHIP_STORE_WAITS) name = v->always ? "Always not saved yet" : "Off not saved yet";
    else if (v->store == MODCHIP_STORE_FAILED) name = v->always ? "Save failed: Always" :
        s->selected == MODCHIP_REMOTE ? "Off not saved: OK retries" : "Off not saved";
    for (i = 0; i < PAGE_COLS; ++i) title[i] = *name ? (uint8_t)*name++ : ' ';

    l.n = 0;
    if (s->details) {
        static const char *const labels[] = {"Accepted", "UART errors", "Invalid"};
        const uint32_t counts[] = {v->accepted, v->errors, v->invalid};
        if (v->heard) age(&l, v->heard_s);
        else put(&l, v->link == MODCHIP_NO_MODULE ? "--" : "Never");
        row(page, at++, 0, "Last heard", &l);
        l.n = 0;
        put(&l, !v->heard ? "--" : v->phone ? "Yes" : "No");
        row(page, at++, 0, "Phone (last)", &l);
        for (i = 0; i < 3; ++i) {
            l.n = 0;
            if (v->diagnostics) num(&l, counts[i]);
            else put(&l, "--");
            row(page, at++, 0, labels[i], &l);
        }
        return;
    }
    if (v->link == MODCHIP_NO_MODULE) put(&l, "--");
    else if (v->always) put(&l, "Always");
    else if (v->grant_s) minutes(&l, v->grant_s);
    else put(&l, "Off");
    row(page, at++, s->selected == MODCHIP_REMOTE, "Remote control", &l);

    l.n = 0;
    /* The runner refuses to switch it on without an APRS side: say so. */
    put(&l, v->tnc ? "On" : v->tx_ready ? "Off" : "Start APRS");
    row(page, at++, s->selected == MODCHIP_TNC, "Phone TNC", &l);

    l.n = 0;
    put(&l, v->link == MODCHIP_NO_MODULE ? "No module" : v->link == MODCHIP_ACTIVE ? "Active" : "Quiet");
    row(page, at++, s->selected == MODCHIP_LINK_ROW, "Link", &l);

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
        age(&l, v->heard_s);
    }
    row(page, at++, 0, "XIAO", &l);

    l.n = 0;
    put(&l, v->info && v->build[0] ? v->build : "--");
    row(page, 6, 0, "XIAO build", &l);
}

unsigned modchip_key(struct modchip_page *s, const struct modchip_view *v, unsigned key)
{
    if (s->details) {
        if (key == MODCHIP_OK) s->details = 0;
        return MODCHIP_NONE;
    }
    if (key == MODCHIP_UP || key == MODCHIP_DOWN) {
        s->selected = (uint8_t)((s->selected + (key == MODCHIP_UP ? 2u : 1u)) % 3u);
        return MODCHIP_NONE;
    }
    if (key != MODCHIP_OK) return MODCHIP_NONE;
    if (s->selected == MODCHIP_LINK_ROW) {
        s->details = 1;
        return MODCHIP_NONE;
    }
    if (s->selected == MODCHIP_REMOTE) {
        /* Storing Off needs no module, and comes before any new grant. */
        if (v->store == MODCHIP_STORE_FAILED && !v->always) return MODCHIP_RETRY;
        if (v->link == MODCHIP_NO_MODULE) return MODCHIP_NONE;
        return v->always ? MODCHIP_REVOKE : v->grant_s ? MODCHIP_ALWAYS : MODCHIP_GRANT; /* Off, 30 min, Always */
    }
    if (s->selected != MODCHIP_TNC) return MODCHIP_NONE;
    return v->tnc ? MODCHIP_TNC_OFF : v->tx_ready ? MODCHIP_TNC_ON : MODCHIP_NONE;
}
