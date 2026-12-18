/* FBZ: screen updates for head framebuffer mode (target/ui/head_fb.S,
 * notes/HEAD-UI.md "Framebuffer mode"). Shared by every sender.
 *
 * A link frame at offset FBZ_LINK + i carries tokens decoded into the head
 * framebuffer from byte i (16 pages x 320 column bytes):
 *   00..7F  skip t+1 bytes        80..BF  t-7F literal bytes follow
 *   C0..FC  next byte, t-BF times
 * The head redraws when a frame's output reaches the framebuffer end, so the
 * encoder runs an update to the end once it has started: the last frame of
 * an update commits it, earlier ones do not (no tearing).
 *
 * Streaming use, so a sender needs no whole-screen buffers:
 *   fbz_begin(&s);
 *   while (s.pos < FBZ_BYTES || s.ready) {
 *       if (s.ready) { send(FBZ_LINK + s.start, s.buf, s.len); fbz_sent(&s); continue; }
 *       n = bytes available from s.pos (old and new contents);
 *       fbz_feed(&s, old + s.pos, new + s.pos, n);
 *   }
 * fbz_feed may stop early with s.ready set; feed the rest after sending. */
#ifndef FBZ_H
#define FBZ_H
#include <stdint.h>

#define FBZ_W 320u
#define FBZ_BYTES 5120u
#define FBZ_LINK 0x1000u
#ifndef FBZ_FRAME
#define FBZ_FRAME 1024u          /* token bytes per link frame */
#endif
#define FBZ_COST 1300u           /* head decode instructions per frame: the USART3 ISR
                                    * may take about one byte time, as 1.29's page copy did */
#define FBZ_MARK_AT 0x43fu       /* display block byte: FBZ_MARK = framebuffer mode */
#define FBZ_MARK 0xfbu

struct fbz {
    uint16_t pos;                /* next screen byte to encode */
    uint16_t start;              /* screen byte where buf's frame begins */
    uint16_t len;                /* token bytes in buf */
    uint16_t cost;               /* head decode work of buf's frame */
    uint8_t open;                /* an update has frames in flight: finish it */
    uint8_t ready;               /* buf holds a frame to send */
    uint8_t buf[FBZ_FRAME];
};

void fbz_begin(struct fbz *s);
unsigned fbz_feed(struct fbz *s, const uint8_t *old, const uint8_t *now, unsigned n);
void fbz_sent(struct fbz *s);

#endif
