/* Host tests: an AX.25 UI frame as APRSdroid writes it, to APDR17 via WIDE1-1. */
#ifndef TEST_UI_FRAME_H
#define TEST_UI_FRAME_H
#include <stdint.h>
#include <string.h>
#include "link_msg.h"
static unsigned ui_addr(uint8_t *f, const char *call, unsigned ssid, unsigned flags)
{
    unsigned i, len = (unsigned)strlen(call);
    for (i = 0; i < 6; ++i) f[i] = (uint8_t)((i < len ? call[i] : ' ') << 1);
    f[6] = (uint8_t)(0x60u | ssid << 1 | flags);
    return 7;
}
static struct link_msg_req ui_frame(const char *src, unsigned ssid, const char *info)
{
    struct link_msg_req q;
    unsigned n = 0, il = (unsigned)strlen(info);
    memset(&q, 0, sizeof q);
    n += ui_addr(q.frame + n, "APDR17", 0, 0x80);
    n += ui_addr(q.frame + n, src, ssid, 0);
    n += ui_addr(q.frame + n, "WIDE1", 1, 1);
    q.frame[n++] = 0x03; q.frame[n++] = 0xf0;
    if (il > LINK_FRAME_MAX - n) il = LINK_FRAME_MAX - n;
    memcpy(q.frame + n, info, il);
    q.len = (uint8_t)(n + il);
    return q;
}
#endif
