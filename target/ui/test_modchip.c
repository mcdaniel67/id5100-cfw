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

    /* No module: nothing to grant; messages still reflect the build. */
    fresh();
    v.messaging = 1;
    modchip_render(&s, &v, page);
    assert(line_is(0, "Modchip                   "));
    assert(row_is(2, 1, "Remote control", "--"));
    assert(row_is(4, 0, "Link", "No module"));
    assert(row_is(5, 0, "XIAO", "Not heard"));
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_NONE);

    /* Linked at 153,600, identity known, nothing granted. */
    v.link = MODCHIP_153600; v.heard = 1; v.heard_s = 1; v.info = 1;
    v.ip[0] = 192; v.ip[1] = 168; v.ip[2] = 1; v.ip[3] = 40;
    strcpy(v.build, "bce8a78");
    fresh();
    modchip_render(&s, &v, page);
    assert(row_is(2, 1, "Remote control", "Off"));
    assert(row_is(3, 0, "Phone messages", "Off"));
    assert(row_is(4, 0, "Link", "153,600"));
    assert(row_is(5, 0, "XIAO", "192.168.1.40"));
    assert(row_is(6, 0, "XIAO build", "bce8a78"));
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_GRANT);
    v.grant_s = 30u * 60u - 5u;
    fresh();
    modchip_render(&s, &v, page);
    assert(row_is(2, 1, "Remote control", "30 min"));
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_REVOKE);

    /* The other row: phone messaging. */
    assert(modchip_key(&s, &v, MODCHIP_DOWN) == MODCHIP_NONE && s.selected == MODCHIP_MESSAGES);
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_MSG_ON);
    v.msg_s = 61;
    fresh();
    modchip_render(&s, &v, page);
    assert(row_is(2, 0, "Remote control", "30 min"));
    assert(row_is(3, 1, "Phone messages", "2 min"));
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_MSG_OFF);
    assert(modchip_key(&s, &v, MODCHIP_UP) == MODCHIP_NONE && s.selected == MODCHIP_REMOTE);

    /* A standalone build has no messaging to switch. */
    v.messaging = 0; s.selected = MODCHIP_MESSAGES;
    fresh();
    modchip_render(&s, &v, page);
    assert(row_is(3, 1, "Phone messages", "n/a"));
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_NONE);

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

    /* With the launcher: Apps on top, the build on the Link line. */
    memset(&v, 0, sizeof v);
    v.link = MODCHIP_153600; v.heard = v.info = v.messaging = 1;
    v.ip[0] = 192; v.ip[1] = 168; v.ip[2] = 100; v.ip[3] = 200;
    strcpy(v.build, "bce8a78");
    v.apps = MODCHIP_APPS_READY;
    s.selected = MODCHIP_APPS;
    fresh();
    modchip_render(&s, &v, page);
    assert(row_is(2, 1, "Apps", "Open"));
    assert(row_is(3, 0, "Remote control", "Off"));
    assert(row_is(4, 0, "Phone messages", "Off"));
    assert(row_is(5, 0, "Link", "153,600 bce8a78"));
    assert(row_is(6, 0, "XIAO", "192.168.100.200"));
    assert(modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_LAUNCH);
    assert(!modchip_key(&s, &v, MODCHIP_DOWN) && s.selected == MODCHIP_REMOTE);
    assert(!modchip_key(&s, &v, MODCHIP_DOWN) && s.selected == MODCHIP_MESSAGES);
    assert(!modchip_key(&s, &v, MODCHIP_DOWN) && s.selected == MODCHIP_APPS);
    assert(!modchip_key(&s, &v, MODCHIP_UP) && s.selected == MODCHIP_MESSAGES);
    s.selected = MODCHIP_APPS; v.apps = MODCHIP_APPS_BUSY;
    fresh();
    modchip_render(&s, &v, page);
    assert(row_is(2, 1, "Apps", "Busy") && modchip_key(&s, &v, MODCHIP_OK) == MODCHIP_NONE);

    /* The head draws it as a list with OK, like the APRS settings list. */
    ui_panel_mark(page, PANEL_LIST);
    page[5] |= PANEL_SELECT;
    assert(ui_panel_kind(page) == PANEL_LIST && adl_panel(page, record));
    printf("modchip passed: rows, cursor, grant/revoke, messaging, apps, older XIAO, panel record\n");
    return 0;
}
