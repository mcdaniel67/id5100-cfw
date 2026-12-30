/* Host test: MENU > Modchip page model, and that the head draws its rows. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "modchip.h"
#include "aprs_adl_build.h"
#include "panel_layout.h"
#include "../platform/plat.h"

static uint8_t page[PAGE_BYTES];
static uint8_t record[ADL_SIZE];
static int line_is(unsigned n, const char *want);

static void fresh(void)
{
    memset(page, ' ', sizeof page);
    page[0] = 9; page[1] = 85; page[2] = 0;   /* what the stock Version builder leaves */
}
/* The row as modchip.c lays it out: cursor, label at column 2, value flush right. */
static int row_is(unsigned n, int selected, const char *label, const char *value)
{
    char want[PAGE_COLS + 1];
    memset(want, ' ', PAGE_COLS);
    want[PAGE_COLS] = 0;
    if (selected) want[0] = '>';
    memcpy(want + 2, label, strlen(label));
    memcpy(want + PAGE_COLS - strlen(value), value, strlen(value));
    return line_is(n, want);
}
static int line_is(unsigned n, const char *want)
{
    char got[PAGE_COLS + 1];
    memcpy(got, page + PAGE_HDR + PAGE_COLS * n, PAGE_COLS);
    got[PAGE_COLS] = 0;
    if (strcmp(got, want)) { printf("row %u: [%s]\n   want [%s]\n", n, got, want); return 0; }
    return 1;
}

int main(void)
{
    struct modchip_page s = {0};
    struct modchip_view v = {0};

    /* No module: nothing to grant; the TNC needs an APRS side. */
    fresh();
    modchip_render(&s, &v, page);
    assert(line_is(0, "Modchip                   "));
    assert(row_is(2, 1, "Remote control", "--"));
    assert(row_is(3, 0, "Phone TNC", "Start APRS"));
    assert(row_is(4, 0, "Link", "No module"));
    assert(row_is(5, 0, "XIAO", "--"));
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_NONE);

    /* Linked, identity known, nothing granted. */
    v.link = MODCHIP_ACTIVE; v.tx_ready = 1; v.heard = 1; v.heard_s = 1; v.info = 1;
    v.ip[0] = 192; v.ip[1] = 168; v.ip[2] = 1; v.ip[3] = 40;
    strcpy(v.build, "bce8a78");
    fresh();
    modchip_render(&s, &v, page);
    assert(row_is(2, 1, "Remote control", "Off"));
    assert(row_is(3, 0, "Phone TNC", "Off"));
    assert(row_is(4, 0, "Link", "Active"));
    assert(row_is(5, 0, "XIAO", "192.168.1.40"));
    assert(row_is(6, 0, "XIAO build", "bce8a78"));
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_GRANT);
    v.grant_s = 30u * 60u - 5u;
    fresh();
    modchip_render(&s, &v, page);
    assert(row_is(2, 1, "Remote control", "30 min"));
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_ALWAYS);
    v.always = 1;
    fresh();
    modchip_render(&s, &v, page);
    assert(row_is(2, 1, "Remote control", "Always"));
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_REVOKE);
    /* The title says when flash does not hold the choice yet: a power cycle would bring the old one back. */
    {
        static const char *const want[2][4] = {
            {"Modchip", "Saving Off...", "Off not saved yet", "Off not saved: OK retries"},
            {"Modchip", "Saving Always...", "Always not saved yet", "Save failed: Always"}};
        for (unsigned on = 0; on < 2; ++on) for (unsigned k = 0; k < 4; ++k) {
            char line[PAGE_COLS + 1];
            memset(line, ' ', PAGE_COLS); line[PAGE_COLS] = 0;
            assert(strlen(want[on][k]) <= PAGE_COLS);
            memcpy(line, want[on][k], strlen(want[on][k]));
            v.always = (uint8_t)on; v.store = (uint8_t)k; v.grant_s = 0;
            fresh();
            modchip_render(&s, &v, page);
            assert(line_is(0, line) && row_is(2, 1, "Remote control", on ? "Always" : "Off"));
            ui_panel_mark(page, PANEL_LIST);
            assert(adl_panel(page, record));
            assert(modchip_key(&s, &v, MODCHIP_OK) ==
                   (on ? MODCHIP_REVOKE : k == MODCHIP_STORE_FAILED ? MODCHIP_RETRY : MODCHIP_GRANT));
        }
        /* Storing Off again works with the module gone. */
        v.always = 0; v.store = MODCHIP_STORE_FAILED; v.link = MODCHIP_NO_MODULE;
        assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_RETRY);
        v.store = MODCHIP_STORED; v.link = MODCHIP_ACTIVE; v.grant_s = 30u * 60u - 5u;
    }

    /* The other row: the phone KISS TNC. */
    assert(modchip_key(&s, &v, MODCHIP_DOWN) == MODCHIP_NONE && s.selected == MODCHIP_TNC);
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_TNC_ON);
    v.tnc = 1;
    fresh();
    modchip_render(&s, &v, page);
    assert(row_is(2, 0, "Remote control", "30 min"));
    assert(row_is(3, 1, "Phone TNC", "On"));
    /* Off always works, even after the APRS side went away. */
    v.tx_ready = 0;
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_TNC_OFF);
    v.tnc = 0;
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_NONE);
    v.tx_ready = 1;
    assert(modchip_key(&s, &v, MODCHIP_UP) == MODCHIP_NONE && s.selected == MODCHIP_REMOTE);

    /* An older XIAO: no identity, only when it was last heard. */
    v.info = 0; v.heard_s = 7;
    fresh();
    modchip_render(&s, &v, page);
    assert(row_is(5, 0, "XIAO", "Heard 7s ago"));
    assert(row_is(6, 0, "XIAO build", "--"));
    v.info = 1; memset(v.ip, 0, 4);
    fresh();
    modchip_render(&s, &v, page);
    assert(row_is(5, 0, "XIAO", "No Wi-Fi"));

    /* The head draws it as a list with OK, like the APRS settings list. */
    ui_panel_mark(page, PANEL_LIST);
    page[5] |= PANEL_SELECT;
    assert(ui_panel_kind(page) == PANEL_LIST && adl_panel(page, record));
    /* Link is a read-only child even while the TNC can transmit and a save needs retry. */
    v.store = MODCHIP_STORE_FAILED;
    v.tnc = 1;
    assert(modchip_key(&s, &v, MODCHIP_UP) == MODCHIP_NONE && s.selected == MODCHIP_LINK_ROW);
    modchip_render(&s, &v, page);
    assert(row_is(4, 1, "Link", "Active"));
    assert(line_is(0, "Off not saved             "));
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_NONE && s.details);
    assert(modchip_key(&s, &v, MODCHIP_UP) == MODCHIP_NONE && s.selected == MODCHIP_LINK_ROW);
    assert(modchip_key(&s, &v, MODCHIP_DOWN) == MODCHIP_NONE && s.details);
    v.accepted = UINT32_MAX;
    modchip_render(&s, &v, page);
    assert(line_is(0, "Link stats unavailable    "));
    assert(row_is(2, 0, "Last heard", "7s ago"));
    assert(row_is(4, 0, "Accepted", "--"));
    assert(row_is(5, 0, "UART errors", "--"));
    assert(row_is(6, 0, "Invalid", "--"));
    v.diagnostics = v.phone = 1;
    v.heard_s = 120;
    v.errors = UINT32_MAX;
    v.invalid = 123;
    modchip_render(&s, &v, page);
    assert(line_is(0, "Link details              "));
    assert(row_is(2, 0, "Last heard", "2m ago"));
    assert(row_is(3, 0, "Phone (last)", "Yes"));
    assert(row_is(4, 0, "Accepted", "4294967295"));
    assert(row_is(5, 0, "UART errors", "4294967295"));
    assert(row_is(6, 0, "Invalid", "123"));
    assert(adl_panel(page, record));
    v.heard = 0;
    modchip_render(&s, &v, page);
    assert(row_is(2, 0, "Last heard", "Never"));
    assert(row_is(3, 0, "Phone (last)", "--"));
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_NONE && !s.details && s.selected == MODCHIP_LINK_ROW);
    assert(modchip_key(&s, &v, MODCHIP_DOWN) == MODCHIP_NONE && s.selected == MODCHIP_REMOTE);
    assert(modchip_key(&s, &v, MODCHIP_DOWN) == MODCHIP_NONE && s.selected == MODCHIP_TNC);
    assert(modchip_key(&s, &v, MODCHIP_DOWN) == MODCHIP_NONE && s.selected == MODCHIP_LINK_ROW);
    printf("modchip passed: rows, cursor, grant/revoke, phone TNC, Link details, older XIAO, panel record\n");
    return 0;
}
