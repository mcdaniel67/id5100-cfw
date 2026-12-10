/* APRS draw list (ADL v1): MAIN composes, the head executes.
 *
 * MAIN writes one record into the free tail of the 0x444-byte display block
 * at +0x340 (RAM 0xFD4 on MAIN, 0x20001B90 in the head's published copy). The
 * stock delta sender carries it with the rest of the block. The head runs the
 * stock painter for the screen, then validates the record and executes its
 * operations. A missing, stale or corrupt record leaves the stock screen.
 *
 * Evidence for the location: the home painter and its overlays never read
 * +0x340..+0x43F in simulation (tools/headsim/home_drill.py plus a 27-run
 * band-data fuzz), and MAIN code names no address in 0xFD4..0x10D3. Stock
 * screen rebuilds did clear it (memset 0xC9C, 0x438) right before the sender;
 * from MAIN 1.61 the four clears stop at +0x33F (build_platform_hooks.py).
 * Layout and limits: notes/APRS-UI.md#aprs-side. */
#ifndef ID5100_APRS_ADL_H
#define ID5100_APRS_ADL_H

#include <stdint.h>

#define ADL_OFFSET 0x340u          /* inside the display block */
#define ADL_SIZE 0x100u            /* up to the +0x440 change marker */
#define ADL_HEADER 8u
#define ADL_MAX_OPS (ADL_SIZE - ADL_HEADER)
#define ADL_MAGIC0 'A'
#define ADL_MAGIC1 'D'
#define ADL_VERSION 1u

/* record[3]: which stock screen the list belongs to. */
#define ADL_SCREEN_HOME 0xF0u      /* classes 1-4 with dual-watch (+0x68 bit 6) */
#define ADL_SCREEN_PANEL 0x1Du     /* tagged APRS Version page (UIKit kinds 1-4) */

/* Header: 'A' 'D' version screen seq length crc_lo crc_hi.
 * CRC-16/CCITT-FALSE over bytes 2..5 then the operation bytes. */

/* Operations. Coordinates are absolute pixels; x is little-endian 16-bit.
 * The stock primitives clip to the 320x128 framebuffer. */
enum adl_op {
    ADL_CLEAR = 1,  /* x16 y w16 h          clear to background */
    ADL_FILL = 2,   /* x16 y w16 h          set pixels           */
    ADL_XOR = 3,    /* x16 y w16 h          invert pixels        */
    ADL_TEXT = 4,   /* x16 y w16 style len chars...              */
    ADL_ROW = 5,    /* x16 y style row skip  text from page row   */
    ADL_CIRCLE = 6, /* x16 y r              one-pixel outline    */
};
#define ADL_RECT_BYTES 7u
#define ADL_TEXT_BYTES 8u          /* plus len characters */
#define ADL_ROW_BYTES 7u
#define ADL_CIRCLE_BYTES 5u
#define ADL_TEXT_MAX 26u

/* style: bits 0-4 stock font, bits 5-6 alignment in w (0 left, 1 centre,
 * 2 right), bit 7 draw inverted (glyphs on a filled background). */
#define ADL_FONT(style) ((style) & 0x1Fu)
#define ADL_ALIGN(style) (((style) >> 5) & 3u)
#define ADL_INVERT 0x80u
#define ADL_STYLE(font, align, invert) ((uint8_t)((font) | (align) << 5 | ((invert) ? ADL_INVERT : 0u)))

/* Version-page rows referenced by ADL_ROW: page at +0x88, rows of 26 from +9. */
#define ADL_PAGE_OFFSET 0x88u
#define ADL_PAGE_ROWS 7u
#define ADL_PAGE_COLS 26u

static inline uint16_t adl_crc(const uint8_t *record, unsigned length)
{
    uint16_t crc = 0xFFFFu;
    unsigned i, bit;
    for (i = 2; i < ADL_HEADER + length; i = i == 5u ? ADL_HEADER : i + 1u) {
        crc ^= (uint16_t)(record[i] << 8);
        for (bit = 0; bit < 8; ++bit)
            crc = (uint16_t)((crc & 0x8000u) ? ((unsigned)crc << 1) ^ 0x1021u : (unsigned)crc << 1);
    }
    return crc;
}

#endif
