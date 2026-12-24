/* Bell 202 demodulator: per-tone sliding quadrature correlators over one bit,
 * per-tone AGC (absorbs the WXALT RC twist, notes/APRS-RX.md §1), a DPLL at
 * 8 samples/bit, NRZI, then an HDLC deframer with CRC-16/X.25. */
#include "afsk.h"
#include "../../ais.h"
#include <stddef.h>

#ifdef AFSK_YTRACE
int16_t afsk_ytr[AFSK_YTR_N];
uint32_t afsk_ytr_n;
#endif

static const int8_t sin64[64] = {
    0, 12, 25, 37, 49, 60, 71, 81, 90, 98, 106, 112, 117, 122, 125, 126,
    127, 126, 125, 122, 117, 112, 106, 98, 90, 81, 71, 60, 49, 37, 25, 12,
    0, -12, -25, -37, -49, -60, -71, -81, -90, -98, -106, -112, -117, -122, -125, -126,
    -127, -126, -125, -122, -117, -112, -106, -98, -90, -81, -71, -60, -49, -37, -25, -12
};

/* Front end: 65-tap linear-phase FIR, 950-2450 Hz passband shaped to the
 * inverse of the WXALT RC ladder (R503 10k/C717 10n, R498 100k/C709 1n,
 * R905 1k/C1202 4.7n at the CPU pin): ladder+FIR is flat across the two tones
 * and everything below 300 Hz is down >70 dB. Q12. Generated in
 * notes/APRS-RX.md §1 (numpy, frequency sampling + Hamming). */
static const int16_t fir_q12[AFSK_FIR_N] = {
    -13, 18, 27, -24, -31, 38, 7, -115, -27, 156, -10, -182, 196, 381, -241, -374, 442, 204, -1048, -431, 1154, 10, -1513, 954, 2806, -920, -2627, 2889, 3501, -6999, -10341, 4399, 15420, 4399, -10341, -6999, 3501, 2889, -2627, -920, 2806, 954, -1513, 10, 1154, -431, -1048, 204, 442, -374, -241, 381, 196, -182, -10, 156, -27, -115, 7, 38, -31, -24, 27, 18, -13
};

/* LO increments: f / 9600 * 2^32 */
static const uint32_t inc[2] = { 536870912u /* 1200 */, 984263339u /* 2200 */ };

#define PLL_STEP   0x20000000u              /* 2^32 / 8 */

static void zero(void *p, unsigned n)
{
    uint8_t *b = p;
    while (n--) *b++ = 0;
}

void afsk_init(struct afsk *d)
{
    zero(d, sizeof *d);
    d->dc_acc = 512 << 8;
    d->pk[0] = d->pk[1] = 1;
    d->vl[0] = d->vl[1] = 0;
    d->olen = -1;
}

/* Reset shared filter and timing state only on a modem change. Keep
 * counters, output slots and sequence numbers continuous for readers. */
void afsk_change_modem(struct afsk *d)
{
    zero(d, offsetof(struct afsk, st));
    d->dc_acc = 512 << 8;
    d->pk[0] = d->pk[1] = 1;
    d->olen = -1;
}

void afsk_reset_link(struct afsk *d)
{
    d->olen = -1;
    d->flen = 0;
    d->pat = 0;
    d->st.resets++;
}

uint16_t afsk_crc(const uint8_t *p, unsigned n)
{
    uint16_t crc = 0xFFFFu;
    while (n--) {
        unsigned k;
        crc ^= *p++;
        for (k = 0; k < 8; k++)
            crc = (crc & 1u) ? (uint16_t)((crc >> 1) ^ 0x8408u) : (uint16_t)(crc >> 1);
    }
    return (uint16_t)~crc;
}

static void frame_end(struct afsk *d, unsigned ais)
{
    struct afsk_frame *f;
    unsigned n = d->flen, i;
    uint16_t fcs;

    if (n < AFSK_MIN_FRAME) return;
    fcs = (uint16_t)(d->fbuf[n - 2] | (d->fbuf[n - 1] << 8));
    if (afsk_crc(d->fbuf, n - 2) != fcs) { d->st.crc_bad++; return; }
    n -= 2;
    f = &d->slot[d->wr % AFSK_SLOTS];
    f->len = 0;                              /* host sees len 0 while filling */
    if (ais) {
        n = ais_to_aprs(d->fbuf, n, f->data);
        if (!n) { f->seq = (uint16_t)~d->wr; return; }     /* nothing to plot; the old frame here is gone */
    } else
        for (i = 0; i < n; i++) f->data[i] = d->fbuf[i];
    f->seq = (uint16_t)d->wr;
    f->len = (uint16_t)n;
    d->wr++;
    d->st.frames++;
}

static void hdlc_bit(struct afsk *d, unsigned b, unsigned ais)
{
    d->pat = (uint8_t)((d->pat >> 1) | (b ? 0x80u : 0u));
    if (d->pat == 0x7Eu) {                   /* flag */
        d->st.flags++;
        if (d->olen == 7) frame_end(d, ais); /* byte-aligned end of frame */
        d->olen = 0; d->flen = 0; d->oacc = 0;
        return;
    }
    if (d->pat == 0xFEu) { d->olen = -1; d->flen = 0; return; }  /* 7 ones: abort */
    if ((d->pat & 0xFCu) == 0x7Cu) return;   /* 11111 then 0: stuffed bit */
    if (d->olen < 0) return;
    d->oacc = (uint8_t)((d->oacc >> 1) | (b ? 0x80u : 0u));
    if (++d->olen == 8) {
        d->olen = 0;
        if (d->flen >= AFSK_MAX_FRAME) { d->olen = -1; d->flen = 0; return; }
        d->fbuf[d->flen++] = d->oacc;
    }
}

static int32_t mag(int32_t i, int32_t q)
{
    int32_t a = i < 0 ? -i : i, b = q < 0 ? -q : q;
    return a > b ? a + ((b * 3) >> 3) : b + ((a * 3) >> 3);
}

void afsk_sample(struct afsk *d, int32_t x)
{
    int32_t y, m[2], dec;
    unsigned k, raw;
    uint32_t prev;

    d->st.samples++;
    /* DC block, ~12 Hz corner */
    y = x - (d->dc_acc >> 8);
    d->dc_acc += ((x << 8) - d->dc_acc) >> 7;
    if (y > 511) y = 511;
    if (y < -512) y = -512;

    /* equaliser + bandpass */
#if AFSK_FIR == AFSK_FIR_FOLDED
    /* /2 taps: the window is contiguous (hist[fpos] mirrors hist[fpos + N]),
     * and the symmetric pairs share one multiply. Exact integer sum, so this
     * is bit-identical to the direct form below. */
    {
        int32_t acc = 0;
        const int16_t *h;
        unsigned j;
        d->hist[d->fpos] = (int16_t)y;
        d->hist[d->fpos + AFSK_FIR_N] = (int16_t)y;
        h = &d->hist[d->fpos + 1u];          /* h[0] oldest ... h[64] newest */
        for (j = 0; j < 32u; j++)
            acc += (int32_t)fir_q12[j] * (int32_t)(h[j] + h[64u - j]);
        acc += (int32_t)fir_q12[32] * h[32];
        d->fpos = (uint8_t)(d->fpos + 1u == AFSK_FIR_N ? 0u : d->fpos + 1u);
        y = acc >> 12;
        if (y > 8191) y = 8191;
        if (y < -8192) y = -8192;
    }
#else
    {
        int32_t acc = 0;
        unsigned j, pos;
        d->hist[d->fpos] = (int16_t)y;
        pos = d->fpos;
        for (j = 0; j < AFSK_FIR_N; j++) {
            acc += (int32_t)fir_q12[j] * d->hist[pos];
            pos = pos ? pos - 1u : AFSK_FIR_N - 1u;
        }
        d->fpos = (uint8_t)(d->fpos + 1u == AFSK_FIR_N ? 0u : d->fpos + 1u);
        y = acc >> 12;
        if (y > 8191) y = 8191;
        if (y < -8192) y = -8192;
    }
#endif

#ifdef AFSK_YTRACE
    if (afsk_ytr_n < AFSK_YTR_N) afsk_ytr[afsk_ytr_n++] = (int16_t)y;
#endif

    /* sliding quadrature correlators, one bit long */
    for (k = 0; k < 2; k++) {
        unsigned p = d->ph[k] >> 26;
        int32_t vi = y * sin64[(p + 16u) & 63u];   /* cos */
        int32_t vq = y * sin64[p];
        d->ph[k] += inc[k];
        d->si[k] += vi - d->hi[k][d->hpos];
        d->sq[k] += vq - d->hq[k][d->hpos];
        d->hi[k][d->hpos] = vi;
        d->hq[k][d->hpos] = vq;
        m[k] = mag(d->si[k], d->sq[k]) >> 7;
        if (m[k] > 32767) m[k] = 32767;
        /* AGC: peak and valley, fast attack, ~0.2 s release */
        if (m[k] > d->pk[k]) d->pk[k] += (m[k] - d->pk[k] + 1) >> 1;
        else d->pk[k] -= (d->pk[k] - m[k]) >> 11;
        if (m[k] < d->vl[k]) d->vl[k] -= (d->vl[k] - m[k] + 1) >> 1;
        else d->vl[k] += (m[k] - d->vl[k]) >> 11;
        if (d->pk[k] <= d->vl[k]) d->pk[k] = d->vl[k] + 1;
    }
    d->hpos = (uint8_t)(d->hpos + 1u == AFSK_WIN ? 0u : d->hpos + 1u);

    /* normalised compare without division:
     * (m0 - c0)/r0 vs (m1 - c1)/r1, c = (pk+vl)/2, r = pk-vl (Dire Wolf-style AGC) */
    {
        int32_t c0 = (d->pk[0] + d->vl[0]) >> 1, r0 = d->pk[0] - d->vl[0];
        int32_t c1 = (d->pk[1] + d->vl[1]) >> 1, r1 = d->pk[1] - d->vl[1];
        int32_t a0 = m[0] > d->pk[0] ? d->pk[0] : m[0], a1 = m[1] > d->pk[1] ? d->pk[1] : m[1];
        if (a0 < d->vl[0]) a0 = d->vl[0];
        if (a1 < d->vl[1]) a1 = d->vl[1];
        dec = (a0 - c0) * r1 - (a1 - c1) * r0;
    }
    raw = dec > 0;                           /* 1 = mark */

    /* DPLL: sample on the signed overflow, nudge toward 0 on transitions */
    prev = (uint32_t)d->pll;
    d->pll = (int32_t)(prev + PLL_STEP);
    if ((int32_t)prev > 0 && d->pll < 0) {
        hdlc_bit(d, raw == d->last_nrzi, 0);    /* NRZI: no change = 1 */
        d->last_nrzi = (uint8_t)raw;
    }
    if (raw != d->last_raw) d->pll -= d->pll >> 2;   /* inertia 0.75 */
    d->last_raw = (uint8_t)raw;
}

/* Flat discriminator at 4 samples/symbol. The two demodulators are
 * mutually exclusive. Reuse the LO phase words for the shift register
 * and timing phase so the published frame ring ABI stays unchanged. */
static void fast_sample(struct afsk *d, int32_t sample, unsigned ais)
{
    /* Least squares inverse of the three-node AN11 RC model at 38400/s,
     * 13 samples newest first, four-sample delay. Only the sign is used.
     * Reuse Bell 202 history while its demodulator is stopped. */
    static const int16_t eq[] = {-45,59,104,165,-193,-225,57,32,70,39,-68,-3,15};
    int16_t *h = d->hist;
    int32_t y = 0;
    unsigned i, raw;
    for (i=12; i; --i) {
        h[i]=h[i-1];
        y+=eq[i]*h[i];
    }
    h[0]=(int16_t)(sample-(d->dc_acc >> 8));
    raw = y+eq[0]*h[0] >= 0;
    unsigned phase = d->ph[1];
    d->dc_acc += ((sample << 8) - d->dc_acc) >> 8;
    /* A transition marks the beginning of a symbol. Pull halfway to
     * that boundary, then sample the centre even during long runs. */
    if (raw != d->last_raw) {
        phase = phase < 128u ? phase / 2u : (phase + 256u) / 2u;
        d->last_raw = (uint8_t)raw;
    }
    if (phase >= 64u && phase < 128u) {
        uint32_t history = d->ph[0];
        unsigned level = ais ? raw : (raw ^ (history >> 11) ^ (history >> 16)) & 1u;
        d->ph[0] = (history << 1) | raw;
        hdlc_bit(d, level == d->last_nrzi, ais);
        d->last_nrzi = (uint8_t)level;
    }
    d->ph[1] = (phase + 64u) & 255u;
    d->st.samples++;
}
void g3ruh_sample(struct afsk *d, int32_t sample) { fast_sample(d, sample, 0); }
void ais_sample(struct afsk *d, int32_t sample) { fast_sample(d, sample, 1); }
