/* ACARS receive. Demodulation:
 *   DC removal -> mix down by 1800 Hz (the MSK centre, 3/16 cycle per sample)
 *   -> 7-tap complex low-pass (1.2 kHz, image at 3.0/4.2 kHz down 22/43 dB)
 *   -> cross-product FM discriminator -> integrate and dump over one bit.
 * The sign of the integrated rotation says which tone (1200 or 2400 Hz) the bit
 * carried. Timing is not tracked: four integrators run at the four possible
 * bit phases and every one feeds its own chains; whichever finds sync wins and
 * duplicates are suppressed. Drift over a 250-character frame stays under one
 * sample for clocks within ~100 ppm. Chains only search a 32-bit shift
 * register; a capture buffer from a small shared pool is claimed at sync
 * (usually only the one to three chains at the right timing sync on a frame).
 *
 * How bits map to tones is not assumed. Each phase runs two chains, one taking
 * the tone as the bit and one taking a tone change as the bit, and frame sync
 * accepts the pattern or its complement. Real captures pin down which one ACARS
 * uses (the "encoding" field reports it).
 *
 * Framing: characters are 7-bit ASCII + odd parity, LSB first. After the
 * pre-key comes '+' '*' SYN SYN SOH; we sync on the last four (0x2A 0x16 0x16
 * 0x01). Body: mode, 7-char address, ack, 2-char label, block id, then STX +
 * text or nothing, ETX (0x83) or ETB (0x97), two BCS bytes. */
#include "acars.h"

#define SYNC_PATTERN 0x0116162Au   /* 2A 16 16 01, first byte in the low bits */
#define ETX 0x83u
#define ETB 0x97u
#define STX 0x02u
#define HEADER 12u                 /* mode + address + ack + label + block */
#define NO_SLOT 0xffu

enum { SEARCH, FRAME };

static const int16_t COS[16] = {16384, 6270, -11585, -15137, 0, 15137, 11585, -6270,
                                -16384, -6270, 11585, 15137, 0, -15137, -11585, 6270};
static const int16_t SIN[16] = {0, 15137, 11585, -6270, -16384, -6270, 11585, 15137,
                                0, -15137, -11585, 6270, 16384, 6270, -11585, -15137};
static const int16_t LPF[ACARS_TAPS] = {278, 2286, 8029, 11582, 8029, 2286, 278};

uint16_t acars_crc(const uint8_t *data, unsigned len)
{
    uint16_t crc = 0;              /* CRC-16/KERMIT: poly 0x1021 reflected, init 0 */
    unsigned i, b;
    for (i = 0; i < len; ++i) {
        crc ^= data[i];
        for (b = 0; b < 8; ++b) crc = (uint16_t)(crc & 1u ? (crc >> 1) ^ 0x8408u : crc >> 1);
    }
    return crc;
}

static unsigned odd_parity_ok(uint8_t c)
{
    c ^= (uint8_t)(c >> 4); c ^= (uint8_t)(c >> 2); c ^= (uint8_t)(c >> 1);
    return c & 1u;
}

static char ch7(uint8_t c)
{
    c &= 0x7fu;
    return (char)(c >= 0x20u && c < 0x7fu ? c : (c == '\r' || c == '\n') ? ' ' : '.');
}

static void copy(char *dst, const uint8_t *src, unsigned n)
{
    unsigned i;
    for (i = 0; i < n; ++i) dst[i] = ch7(src[i]);
    dst[n] = '\0';
}

static void finish(struct acars_rx *rx, struct acars_chain *c, unsigned encoding)
{
    struct acars_msg m;
    const uint8_t *buf = rx->pool[c->slot];
    unsigned i, text_at, text_len, etx = c->etx_at;
    uint16_t crc = acars_crc(buf, etx + 1u);
    uint16_t bcs_le = (uint16_t)(buf[etx + 1u] | buf[etx + 2u] << 8);
    uint16_t bcs_be = (uint16_t)(buf[etx + 2u] | buf[etx + 1u] << 8);

    m.crc_ok = crc == bcs_le || crc == bcs_be;
    if (!m.crc_ok) ++rx->crc_bad;
    /* The same frame arrives through several chains a few samples apart. */
    if (rx->frames && (uint32_t)(rx->n - rx->last_n) < 64u * ACARS_SPB &&
        rx->last_crc == crc && rx->last_len == etx)
        return;
    if (!m.crc_ok && !rx->emit_bad) return;
    rx->last_n = rx->n; rx->last_crc = crc; rx->last_len = (uint16_t)etx;
    if (m.crc_ok) ++rx->frames;

    m.parity_errors = 0;
    for (i = 0; i <= etx; ++i) if (!odd_parity_ok(buf[i])) ++m.parity_errors;
    m.encoding = (uint8_t)encoding;
    m.mode = ch7(buf[0]);
    copy(m.reg, buf + 1, 7);
    m.ack = ch7(buf[8]);
    copy(m.label, buf + 9, 2);
    m.block = ch7(buf[11]);
    m.downlink = m.block >= '0' && m.block <= '9';
    m.msgno[0] = m.flight[0] = '\0';
    text_at = HEADER;
    text_len = 0;
    if (etx > HEADER && (buf[HEADER] & 0x7fu) == STX) {
        text_at = HEADER + 1u;
        text_len = etx - text_at;
        if (m.downlink && text_len >= 10u) {
            copy(m.msgno, buf + text_at, 4);
            copy(m.flight, buf + text_at + 4u, 6);
            text_at += 10u; text_len -= 10u;
        }
    }
    if (text_len > ACARS_TEXT_MAX) text_len = ACARS_TEXT_MAX;
    copy(m.text, buf + text_at, text_len);
    if (rx->sink) rx->sink(rx->ctx, &m);
}

static void release(struct acars_rx *rx, struct acars_chain *c)
{
    if (c->slot < ACARS_POOL) rx->pool_used = (uint8_t)(rx->pool_used & ~(1u << c->slot));
    c->slot = NO_SLOT;
    c->state = SEARCH;
}

static void chain_bit(struct acars_rx *rx, struct acars_chain *c, unsigned bit, unsigned encoding)
{
    if (c->state == SEARCH) {
        c->shift = (c->shift >> 1) | ((uint32_t)bit << 31);
        if (c->shift == SYNC_PATTERN || c->shift == ~SYNC_PATTERN) {
            unsigned k;
            for (k = 0; k < ACARS_POOL && (rx->pool_used & (1u << k)); ++k) {}
            if (k == ACARS_POOL) { ++rx->no_buffer; return; }   /* all buffers busy */
            rx->pool_used = (uint8_t)(rx->pool_used | (1u << k));
            c->slot = (uint8_t)k;
            c->invert = c->shift != SYNC_PATTERN;
            c->state = FRAME; c->len = 0; c->nbits = 0; c->etx_at = 0;
        }
        return;
    }
    c->byte = (uint8_t)((c->byte >> 1) | ((bit ^ c->invert) << 7));
    if (++c->nbits < 8u) return;
    c->nbits = 0;
    rx->pool[c->slot][c->len++] = c->byte;
    if (!c->etx_at && c->len > HEADER && (c->byte == ETX || c->byte == ETB))
        c->etx_at = (uint8_t)(c->len - 1u);
    if (c->etx_at && c->len == c->etx_at + 3u) { finish(rx, c, encoding); release(rx, c); }
    else if (c->len >= ACARS_RAW_MAX || (c->etx_at == 0 && c->len >= ACARS_RAW_MAX - 2u))
        release(rx, c);             /* no ETX in range: not a frame */
}

void acars_init(struct acars_rx *rx, acars_sink sink, void *ctx)
{
    unsigned i, j;
    uint8_t *p = (uint8_t *)rx;
    for (i = 0; i < sizeof *rx; ++i) p[i] = 0;
    for (i = 0; i < ACARS_SPB; ++i)
        for (j = 0; j < 2u; ++j) { rx->ch[i][j].state = SEARCH; rx->ch[i][j].slot = NO_SLOT; }
    rx->sink = sink;
    rx->ctx = ctx;
}

void acars_sample(struct acars_rx *rx, int16_t sample)
{
    int32_t x, zi = 0, zq = 0, d;
    unsigned k, phase = rx->n & 15u, slot;

    rx->dc += sample - (rx->dc >> 6);                 /* ~25 Hz high-pass */
    x = sample - (rx->dc >> 6);
    /* Optional equalizer: undo up to two RC low-pass poles (y = x - a*x[-1]).
     * Unnormalized: only the discriminator's sign matters downstream. */
    for (k = 0; k < rx->eq_stages && k < 2u; ++k) {
        int32_t y = x - ((rx->eq_a * rx->eq_prev[k]) >> 15);
        rx->eq_prev[k] = x;
        x = y;
    }
    if (x > 32767) x = 32767;
    if (x < -32768) x = -32768;
    rx->hi[rx->hpos] = (int16_t)((x * COS[phase]) >> 14);
    rx->hq[rx->hpos] = (int16_t)(-(x * SIN[phase]) >> 14);
    for (k = 0; k < ACARS_TAPS; ++k) {
        unsigned at = (rx->hpos + 1u + k) % ACARS_TAPS;
        zi += rx->hi[at] * LPF[k];
        zq += rx->hq[at] * LPF[k];
    }
    rx->hpos = (uint8_t)((rx->hpos + 1u) % ACARS_TAPS);
    zi >>= 17; zq >>= 17;                             /* Q15 taps; full scale stays < 2^14 */
    d = zq * rx->pi - zi * rx->pq;                    /* Im(z * conj(z_prev)) */
    rx->pi = zi; rx->pq = zq;

    slot = rx->n % ACARS_SPB;
    for (k = 0; k < ACARS_SPB; ++k) rx->acc[k] += d;
    {
        struct acars_chain *direct = &rx->ch[slot][0], *change = &rx->ch[slot][1];
        unsigned tone = rx->acc[slot] > 0;
        rx->acc[slot] = 0;
        chain_bit(rx, direct, tone, slot * 2u);
        chain_bit(rx, change, tone ^ change->prev_tone, slot * 2u + 1u);
        change->prev_tone = (uint8_t)tone;
    }
    ++rx->n;
}
