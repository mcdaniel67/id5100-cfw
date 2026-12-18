/* Version-page overlay: portable C99, no libc, host-tested.
 * All bounds are clamped here, so a bad poke from the PC can never write
 * outside the page buffer (header + 7 x 26). */
#include "plat.h"

static const char default_text[] = "73 DE NOCALL * ID-5100 CFW * HELLO FROM CLAUDE * ";

static void defaults(struct overlay *o)
{
    unsigned i;
    o->mode = OVL_MARQUEE;
    o->line = 0;                            /* blank top row */
    o->col = 0;
    o->width = 26;
    o->speed = 38;                          /* builder runs ~307/s on the radio -> ~8 chars/s */
    o->tick = 0;
    o->shown = 0;
    for (i = 0; i < sizeof default_text - 1 && i < OVL_TEXT_MAX; i++)
        o->text[i] = default_text[i];
    o->text_len = (uint8_t)i;
}

static int is_version_page(const uint8_t *page)
{
    /* line 1 reads "          CPU M  ..." (fff335d5, label 0xFFFCB997) */
    static const char label[] = "CPU M";
    const uint8_t *l1 = page + PAGE_HDR + PAGE_COLS + 7;
    unsigned i;
    for (i = 0; i < 5; i++)
        if (l1[i] != (uint8_t)label[i]) return 0;
    return 1;
}

static char hexc(unsigned v) { v &= 15; return (char)(v < 10 ? '0' + v : 'A' + v - 10); }

void overlay_apply(uint32_t *spare0, struct overlay *o, uint8_t *page)
{
    unsigned line, col, width, len, i, step;
    uint8_t *dst;

    if (*spare0 != OVL_INIT_MAGIC) { defaults(o); *spare0 = OVL_INIT_MAGIC; }
    if (o->mode == OVL_OFF || !is_version_page(page)) return;

    line = o->line < PAGE_LINES ? o->line : PAGE_LINES - 1;
    if (line == 1) return;                      /* never clobber our own signature */
    col = o->col < PAGE_COLS ? o->col : PAGE_COLS - 1;
    width = o->width;
    if (width > PAGE_COLS - col) width = PAGE_COLS - col;
    len = o->text_len <= OVL_TEXT_MAX ? o->text_len : OVL_TEXT_MAX;
    dst = page + PAGE_HDR + line * PAGE_COLS + col;
    o->tick++;
    o->shown++;

    switch (o->mode) {
    case OVL_TEXT:
        for (i = 0; i < width; i++) {
            char c = i < len ? o->text[i] : ' ';
            dst[i] = (uint8_t)((c >= 32 && c < 127) ? c : ' ');
        }
        break;
    case OVL_MARQUEE:
        if (len == 0) return;
        step = o->tick / (o->speed ? o->speed : 1);
        for (i = 0; i < width; i++) {
            char c = o->text[(step + i) % len];
            dst[i] = (uint8_t)((c >= 32 && c < 127) ? c : ' ');
        }
        break;
    case OVL_TICKS: {                           /* "NOCALL TICK 0001A2B3" */
        static const char head[] = "NOCALL TICK ";
        char buf[20];
        unsigned n = 0, k;
        for (k = 0; k < sizeof head - 1; k++) buf[n++] = head[k];
        for (k = 0; k < 8; k++) buf[n++] = hexc(o->tick >> (28 - 4 * k));
        for (i = 0; i < width; i++) dst[i] = (uint8_t)(i < n ? buf[i] : ' ');
        break;
    }
    default:
        break;
    }
}
