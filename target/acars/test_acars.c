/* Host tests for the ACARS receiver against synthetic MSK audio.
 * The generator is independent of the decoder: floating point, continuous
 * phase, its own framing and CRC. It exercises both bit-to-tone conventions,
 * inverted polarity, arbitrary start phase, clock error, noise and a tilted
 * low-pass that approximates the AN11 ladder in notes/APRS-RX.md. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "acars.h"

#define MAXS (ACARS_FS * 4u)
static int16_t audio[MAXS];
static unsigned nsamples;

struct opts {
    int differential, invert;
    double ppm, snr_db, amplitude, tilt_hz;
    unsigned lead;          /* silence before the burst, samples */
    unsigned corrupt_at;    /* byte index to flip (0 = none) */
    unsigned seed;
};

static double frand(unsigned *s) { *s = *s * 1103515245u + 12345u; return ((*s >> 8) & 0xffffff) / 16777216.0; }
static double gauss(unsigned *s)
{
    double u = frand(s) + 1e-12, v = frand(s);
    return sqrt(-2.0 * log(u)) * cos(2.0 * M_PI * v);
}
static uint8_t with_parity(char c)
{
    unsigned b = (unsigned)c & 0x7fu, ones = 0, i;
    for (i = 0; i < 7; ++i) ones += (b >> i) & 1u;
    return (uint8_t)(b | ((ones & 1u) ? 0u : 0x80u));
}
static uint16_t ref_crc(const uint8_t *d, unsigned n)
{
    uint16_t crc = 0; unsigned i, b;
    for (i = 0; i < n; ++i) { crc ^= d[i]; for (b = 0; b < 8; ++b) crc = crc & 1 ? (crc >> 1) ^ 0x8408 : crc >> 1; }
    return crc;
}

/* Build an on-air byte sequence for a message: pre-key, sync, body, BCS, DEL. */
static unsigned frame_bytes(uint8_t *out, const char *body, int text, unsigned corrupt_at)
{
    unsigned n = 0, i, start;
    uint16_t crc;
    for (i = 0; i < 16; ++i) out[n++] = 0xff;
    out[n++] = with_parity('+'); out[n++] = with_parity('*');
    out[n++] = 0x16; out[n++] = 0x16; out[n++] = 0x01;
    start = n;
    for (i = 0; i < 12; ++i) out[n++] = with_parity(body[i]);
    if (text) {
        out[n++] = with_parity(0x02);
        for (i = 12; body[i]; ++i) out[n++] = with_parity(body[i]);
    }
    out[n++] = 0x83;
    crc = ref_crc(out + start, n - start);
    out[n++] = (uint8_t)crc; out[n++] = (uint8_t)(crc >> 8);
    out[n++] = 0x7f;
    if (corrupt_at) out[start + corrupt_at] ^= 0x10;
    return n;
}

static void synth(const char *body, int text, const struct opts *o)
{
    uint8_t bytes[400];
    unsigned nb = frame_bytes(bytes, body, text, o->corrupt_at), nbits = nb * 8u, i;
    unsigned seed = o->seed ? o->seed : 1u;
    double phase = 0.0, bit_rate = 2400.0 * (1.0 + o->ppm * 1e-6);
    double a1 = o->tilt_hz ? exp(-2.0 * M_PI * o->tilt_hz / ACARS_FS) : 0.0, y1 = 0, y2 = 0;
    double sigma = o->amplitude / sqrt(2.0) / pow(10.0, o->snr_db / 20.0);
    unsigned tone = 1, cur_k = ~0u;
    double gain = o->tilt_hz ? 1.0 / (1.0 / (1.0 + pow(1800.0 / o->tilt_hz, 2))) : 1.0;
    nsamples = 0;
    for (i = 0; i < o->lead; ++i) audio[nsamples++] = (int16_t)(o->snr_db < 90 ? sigma * gauss(&seed) : 0);
    for (i = 0; nsamples < MAXS; ++i) {
        double t = (double)i / ACARS_FS;
        unsigned k = (unsigned)(t * bit_rate), bit;
        double s;
        if (k >= nbits) break;
        if (k != cur_k) {                    /* new bit: choose its tone once */
            cur_k = k;
            bit = (bytes[k / 8u] >> (k % 8u)) & 1u;
            if (o->invert) bit ^= 1u;
            tone = o->differential ? tone ^ bit : bit;
        }
        phase += 2.0 * M_PI * (tone ? 2400.0 : 1200.0) / ACARS_FS;
        s = o->amplitude * sin(phase);
        if (o->tilt_hz) { y1 = a1 * y1 + (1 - a1) * s; y2 = a1 * y2 + (1 - a1) * y1; s = y2 * gain; }
        if (o->snr_db < 90) s += sigma * gauss(&seed);
        s += 900.0;                                   /* DC offset */
        if (s > 32767) s = 32767;
        if (s < -32768) s = -32768;
        audio[nsamples++] = (int16_t)s;
    }
    for (i = 0; i < 200 && nsamples < MAXS; ++i) audio[nsamples++] = 900;
}

static struct acars_msg got[8];
static unsigned ngot;
static void sink(void *ctx, const struct acars_msg *m) { (void)ctx; if (ngot < 8) got[ngot] = *m; ++ngot; }

static double eq_hz;                    /* 0 = no equalizer */
static unsigned decode(int emit_bad)
{
    static struct acars_rx rx;
    unsigned i;
    ngot = 0;
    acars_init(&rx, sink, 0);
    rx.emit_bad = (uint8_t)emit_bad;
    if (eq_hz) { rx.eq_stages = 2; rx.eq_a = (int32_t)lround(32768.0 * exp(-2.0 * M_PI * eq_hz / ACARS_FS)); }
    for (i = 0; i < nsamples; ++i) acars_sample(&rx, audio[i]);
    return ngot;
}

static const char DOWN[] = "2.N123AB" "\x15" "H1" "4" "M01AAA0123" "POS N47.6 W122.3 FL350";
static const char UP[] = "2.N987ZX" "\x15" "_d" "A";

static struct opts base(void)
{
    struct opts o;
    memset(&o, 0, sizeof o);
    o.amplitude = 8000; o.snr_db = 99; o.lead = 37; o.seed = 7;
    return o;
}

static void fields_test(void)
{
    struct opts o = base();
    synth(DOWN, 1, &o);
    assert(decode(0) == 1);
    assert(got[0].crc_ok && !got[0].parity_errors && got[0].downlink);
    assert(got[0].mode == '2' && !strcmp(got[0].reg, ".N123AB"));
    assert(!strcmp(got[0].label, "H1") && got[0].block == '4');
    assert(!strcmp(got[0].msgno, "M01A") && !strcmp(got[0].flight, "AA0123"));
    assert(!strcmp(got[0].text, "POS N47.6 W122.3 FL350"));
    synth(UP, 0, &o);
    assert(decode(0) == 1 && got[0].crc_ok && !got[0].downlink);
    assert(!strcmp(got[0].reg, ".N987ZX") && !strcmp(got[0].label, "_d"));
    assert(!got[0].flight[0] && !got[0].text[0]);
}

static void convention_test(void)
{
    int diff, inv;
    unsigned lead;
    for (diff = 0; diff < 2; ++diff)
        for (inv = 0; inv < 2; ++inv)
            for (lead = 30; lead < 38; ++lead) {     /* every start phase */
                struct opts o = base();
                o.differential = diff; o.invert = inv; o.lead = lead;
                synth(DOWN, 1, &o);
                assert(decode(0) == 1 && got[0].crc_ok);
                assert(!strcmp(got[0].flight, "AA0123"));
                assert((got[0].encoding & 1u) == (unsigned)diff);
            }
}

static void corruption_test(void)
{
    struct opts o = base();
    o.corrupt_at = 20;
    synth(DOWN, 1, &o);
    assert(decode(0) == 0);
    assert(decode(1) >= 1 && !got[0].crc_ok);
}

static unsigned rate(struct opts o, unsigned trials)
{
    unsigned ok = 0, t;
    for (t = 0; t < trials; ++t) {
        o.seed = 1000u + t * 77u; o.lead = 30u + t % 7u;
        synth(DOWN, 1, &o);
        if (decode(0) == 1 && got[0].crc_ok && !strcmp(got[0].flight, "AA0123")) ++ok;
    }
    return ok;
}

static void impairment_test(void)
{
    struct opts o = base();
    unsigned trials = 40;
    double snr;
    o.ppm = 150; assert(rate(o, 10) == 10);
    o.ppm = -150; assert(rate(o, 10) == 10);
    o.ppm = 0;
    printf("  decode rate per SNR (%u frames, %u chars each):\n", trials, (unsigned)sizeof DOWN + 7u);
    printf("    SNR dB   flat audio   tilted, no EQ   tilted + EQ\n");
    for (snr = 6; snr <= 18; snr += 3) {
        struct opts flat = o, tilt = o;
        unsigned a, b, c;
        flat.snr_db = snr; tilt.snr_db = snr; tilt.tilt_hz = 500;  /* ~AN11 ladder */
        a = rate(flat, trials); b = rate(tilt, trials);
        eq_hz = 500; c = rate(tilt, trials); eq_hz = 0;
        printf("    %6.0f   %5u/%-5u  %5u/%-8u  %5u/%u\n", snr, a, trials, b, trials, c, trials);
        if (snr >= 15) { assert(a >= trials * 9 / 10); assert(c >= trials * 8 / 10); }
    }
    o.snr_db = 99; o.amplitude = 300;          /* quiet input still decodes */
    assert(rate(o, 5) == 5);
}

static void back_to_back_test(void)
{
    struct opts o = base();
    unsigned first;
    int16_t *copy = malloc(sizeof audio);
    assert(copy);
    synth(DOWN, 1, &o); first = nsamples; memcpy(copy, audio, first * sizeof *audio);
    synth(UP, 0, &o);
    assert(first + nsamples <= MAXS);
    memmove(audio + first, audio, nsamples * sizeof *audio);
    memcpy(audio, copy, first * sizeof *audio);
    nsamples += first;
    free(copy);
    assert(decode(0) == 2);
    assert(!strcmp(got[0].flight, "AA0123") && !strcmp(got[1].reg, ".N987ZX"));
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);       /* keep the rate table if an assert fires */
    assert(acars_crc((const uint8_t *)"123456789", 9) == 0x2189); /* CRC-16/KERMIT check */
    fields_test();
    convention_test();
    corruption_test();
    back_to_back_test();
    impairment_test();
    puts("acars: fields, both bit conventions x polarity x start phase, BCS reject, back-to-back, clock error, noise and ladder tilt passed");
    return 0;
}
