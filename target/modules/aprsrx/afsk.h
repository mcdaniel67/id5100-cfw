/* Bell 202 AFSK demodulator + HDLC deframer for 9600 Hz samples (8/bit).
 * Portable C99, integer only, no libgcc helpers (no 64-bit, no division in
 * the per-sample path), so it runs unchanged on the RX610 and on the host.
 * Design: notes/APRS-RX.md §2. */
#ifndef AFSK_H
#define AFSK_H

#include <stdint.h>

#define AFSK_FS        9600u
#define AFSK_SPB       8u                   /* samples per bit at 1200 Bd */
#define AFSK_MAX_FRAME 330u                 /* AX.25 max incl. FCS */
#define AFSK_MIN_FRAME 18u                  /* 7+7+1+1 + FCS */
#define AFSK_SLOTS     8u
#define AFSK_FIR_N     65u                 /* front-end taps */

/* Front end (notes/APRS-RX.md E2). Both are the same 65-tap linear-phase
 * FIR; FOLDED uses the symmetric coefficient pairs over a contiguous
 * double-length history (33 multiply-accumulates), DIRECT walks all 65 taps
 * with a wrapping index. The two are bit-identical — the dot product is an
 * exact integer sum — so DIRECT is kept only as the A/B reference for a paired
 * live run (compile a second translation unit with -DAFSK_FIR=AFSK_FIR_DIRECT).
 * The host bench proves the identity with AFSK_YTRACE below. */
#define AFSK_FIR_DIRECT 0
#define AFSK_FIR_FOLDED 1
#ifndef AFSK_FIR
#define AFSK_FIR AFSK_FIR_FOLDED
#endif
#ifndef AFSK_WIN
#define AFSK_WIN       10u                 /* correlator window: first null at 960 Hz ~ tone spacing */
#endif

struct afsk_frame {
    uint16_t len;                           /* bytes in data, FCS stripped */
    uint16_t seq;                           /* low 16 bits of the frame count */
    uint8_t  data[AFSK_MAX_FRAME];
};

struct afsk_stats {
    uint32_t samples;
    uint32_t frames;                        /* CRC-good frames stored */
    uint32_t crc_bad;
    uint32_t flags;                         /* HDLC flags seen (carrier evidence) */
    uint32_t resets;                        /* afsk_reset_link calls (gaps) */
};

struct afsk {
    /* front end */
    int32_t  dc_acc;                        /* DC estimate, Q8 */
    /* Front-end history. Always two tap-lengths so the struct layout is the
     * same for every front end: the live paired A/B runs the baseline and the
     * candidate in one module, and the folded FIR (E2) needs the window
     * contiguous. E2 uses hist[fpos] and hist[fpos + 65] as a mirror. */
    int16_t  hist[2 * AFSK_FIR_N];          /* sample written at fpos and fpos+N */
    uint8_t  fpos;
    uint32_t ph[2];                         /* LO phase: [0] mark, [1] space */
    int32_t  hi[2][AFSK_WIN], hq[2][AFSK_WIN];
    int32_t  si[2], sq[2];                  /* sliding sums over one bit */
    int32_t  pk[2], vl[2];                  /* per-tone AGC peak / valley */
    uint8_t  hpos;
    /* clock + bit */
    uint8_t  last_raw, last_nrzi;
    int32_t  pll;
    /* HDLC */
    uint8_t  pat;
    int16_t  olen;                          /* bits in oacc; -1 = hunting */
    uint8_t  oacc;
    uint16_t flen;
    uint8_t  fbuf[AFSK_MAX_FRAME];
    /* output */
    struct afsk_stats st;
    struct afsk_frame slot[AFSK_SLOTS];
    uint32_t wr;                            /* frames written (slot = wr % SLOTS) */
};

#ifdef AFSK_YTRACE
/* Host-only: record each sample's front-end output so a front-end change can
 * be shown to be bit-identical (define AFSK_YTRACE, then read afsk_ytr). */
#ifndef AFSK_YTR_N
#define AFSK_YTR_N 400000
#endif
extern int16_t afsk_ytr[AFSK_YTR_N];
extern uint32_t afsk_ytr_n;
#endif

void afsk_change_modem(struct afsk *);
void g3ruh_sample(struct afsk *, int32_t sample);
void ais_sample(struct afsk *, int32_t sample);     /* the same without the scrambler; frames become APRS items (ais.h) */
void afsk_init(struct afsk *d);
/* x: raw ADC sample (any DC offset, roughly 0..1023). */
void afsk_sample(struct afsk *d, int32_t x);
/* Drop a frame in progress (e.g. after lost samples); keeps the front end. */
void afsk_reset_link(struct afsk *d);
uint16_t afsk_crc(const uint8_t *p, unsigned n);   /* CRC-16/X.25 */

#endif
