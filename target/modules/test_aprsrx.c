/* Host test for the aprsrx demodulator (target/modules/aprsrx/afsk.c).
 *
 * Builds AX.25 UI frames, HDLC-encodes them (flags, bit stuffing, NRZI),
 * synthesises continuous-phase Bell 202 at a configurable baud error,
 * optionally pre-emphasises (mic-input senders), runs the audio through a
 * simulation of the radio's WXALT RC ladder (R503 10k/C717 10n, R498 100k/
 * C709 1n; notes/APRS-RX.md §1), adds channel noise, quantises to the 10-bit
 * ADC around mid-scale, and counts what the demodulator recovers.
 *
 * Two channel models (struct chan .model, default CHAN_TAP):
 *   CHAN_TAP   the measured idle spectrum of the real tap: white noise through
 *              tapnoise.h, whose FIR comes from 31 live ring snaps
 *              (tools/aprs_rx_noise.py). Sub-300 Hz sits ~19 dB above the tone
 *              band and little survives above 2.4 kHz, so this is the model
 *              that penalises a front end with a weak low-frequency skirt.
 *   CHAN_WHITE the older white-noise + gentle-random-walk model, kept as
 *              named scenarios so earlier runs stay comparable.
 * APRSRX_CHAN=white|tap overrides the default; APRSRX_TAP=<scale> sets the tap
 * level (1.0 = measured idle).
 *
 * Exit status is non-zero if any scenario falls below its floor. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aprsrx/afsk.h"
#include "../ais.h"
#include "tapnoise.h"

static struct afsk D;

/* ---- tiny PRNG + Gaussian ---- */
static uint32_t rng = 1;
static double urand(void) { rng = rng * 1664525u + 1013904223u; return ((rng >> 8) + 0.5) / 16777216.0; }
static double grand(void) { return sqrt(-2 * log(urand())) * cos(2 * M_PI * urand()); }

/* ---- AX.25 UI frame ---- */
static unsigned put_addr(uint8_t *p, const char *call, int ssid, int last)
{
    int i;
    for (i = 0; i < 6; i++) p[i] = (uint8_t)((call[i] && call[i] != '-' ? call[i] : ' ') << 1);
    for (i = 0; call[i] && i < 6; i++) ;
    p[6] = (uint8_t)(0x60 | (ssid << 1) | (last ? 1 : 0));
    return 7;
}

static unsigned make_frame(uint8_t *f, int n)
{
    char info[96];
    unsigned len = 0;
    len += put_addr(f + len, "APZ5RX", 0, 0);
    len += put_addr(f + len, "NOCALL", 9, 0);
    len += put_addr(f + len, "WIDE2 ", 1, 1);
    f[len++] = 0x03; f[len++] = 0xF0;
    snprintf(info, sizeof info, "!1234.56N/00123.45E>test frame %04d example.com receive path", n);
    memcpy(f + len, info, strlen(info));
    len += (unsigned)strlen(info);
    {
        uint16_t c = afsk_crc(f, len);
        f[len++] = (uint8_t)c; f[len++] = (uint8_t)(c >> 8);
    }
    return len;
}

/* ---- bitstream: flags + stuffed frame + flags, NRZI applied later ---- */
static uint8_t bits[40000];
static unsigned nbits;
static void bit(unsigned b) { bits[nbits++] = (uint8_t)b; }
static void flag(void) { unsigned k; for (k = 0; k < 8; k++) bit((0x7E >> k) & 1); }
static void frame_bits(const uint8_t *f, unsigned n, unsigned pre, unsigned post)
{
    unsigned i, k, ones = 0;
    while (pre--) flag();
    for (i = 0; i < n; i++)
        for (k = 0; k < 8; k++) {
            unsigned b = (f[i] >> k) & 1;
            bit(b);
            if (b) { if (++ones == 5) { bit(0); ones = 0; } } else ones = 0;
        }
    while (post--) flag();
}

/* ---- channel ---- */
enum { CHAN_DEFAULT = 0, CHAN_WHITE = 1, CHAN_TAP = 2 };

struct chan {
    double baud;        /* sender baud */
    double amp;         /* peak amplitude at the detector, in ADC LSB (before RC loss) */
    double noise;       /* noise sigma in LSB, white at the detector (before RC) */
    int    preemph;     /* 1 = 6 dB/oct pre-emphasis on the sender (mic input) */
    double twist_db;    /* extra space-tone gain at the sender */
    int    model;       /* CHAN_TAP (0/default) or CHAN_WHITE */
    double tap;         /* CHAN_TAP noise level, 0 = default (opt_tap) */
};

static int opt_model = CHAN_TAP;    /* APRSRX_CHAN=white switches the default */
static double opt_tap = 1.0;        /* APRSRX_TAP=<scale>; 1.0 = idle, TAPN_BUSY_X = picks */
static double cur_tap = 1.0;        /* resolved level for this run */

/* Measured-tap noise: white noise through the tap's median idle spectrum. */
static short tap_hist[TAPN_N];
static unsigned tap_pos;
static void tap_reset(void) { memset(tap_hist, 0, sizeof tap_hist); tap_pos = 0; }
static double tap_noise(void)
{
    long acc = 0;
    unsigned i, j = tap_pos;
    tap_hist[tap_pos] = (short)lrint(grand() * 8000.0);
    tap_pos = (uint16_t)((tap_pos + 1u) % TAPN_N);
    for (i = 0; i < TAPN_N; i++) {
        acc += (long)tapn_q15[i] * tap_hist[j];
        j = (uint16_t)((j + 1u) % TAPN_N);
    }
    /* history is grand()*8000 in a short, so undo both scales */
    return TAPN_GAIN * cur_tap * (double)acc / (32768.0 * 8000.0);
}

static double rc_v1, rc_v2, rc_v3, lf;      /* RC ladder node voltages, LF junk */
static int cur_model;                       /* resolved channel model for this run */
static double rc_step(double vin)
{
    /* 64x oversampled Euler on the three-node ladder: R503/C717, R498/C709,
     * R905/C1202 (CPU-pin filter). R3*C3 = 4.7 us needs the small step. */
    const double R1 = 10e3, C1 = 10e-9, R2 = 100e3, C2 = 1e-9, R3 = 1e3, C3 = 4.7e-9,
                 dt = 1.0 / (9600.0 * 64);
    int s;
    for (s = 0; s < 64; s++) {
        double i1 = (vin - rc_v1) / R1, i2 = (rc_v1 - rc_v2) / R2, i3 = (rc_v2 - rc_v3) / R3;
        rc_v1 += dt * (i1 - i2) / C1;
        rc_v2 += dt * (i2 - i3) / C2;
        rc_v3 += dt * i3 / C3;
    }
    if (cur_model == CHAN_TAP)                  /* measured idle spectrum, ADC side */
        return rc_v3 + tap_noise();
    /* low-frequency wander seen on the radio (FM quieting, carrier offset) */
    lf = getenv("NOLF") ? 0 : lf * 0.999 + 0.6 * grand();
    return rc_v3 + lf;
}

#define ADC_MAX (9600 * 120)
static int16_t adc[ADC_MAX];
static unsigned nadc;

static void adc_put(double v)
{
    v = 512 + v;
    if (v < 0) v = 0;
    if (v > 1023) v = 1023;
    if (nadc < ADC_MAX) adc[nadc++] = (int16_t)floor(v + 0.5);
}

static void synth(const struct chan *c, int frames, int quiet_bits)
{
    static uint8_t f[400];
    double phase = 0, prev = 0, bitpos = 0, spb = 9600.0 / c->baud;
    unsigned i, b, nrzi = 1;
    int n;

    cur_model = c->model ? c->model : opt_model;
    cur_tap = c->tap > 0 ? c->tap : opt_tap;
    rc_v1 = rc_v2 = rc_v3 = lf = 0;
    tap_reset();
    nbits = 0;
    nadc = 0;
    for (n = 0; n < frames; n++) {
        unsigned len = make_frame(f, n);
        frame_bits(f, len, 12, 2);
        for (i = 0; i < (unsigned)quiet_bits; i++) bit(i & 1);   /* idle junk between frames */
    }
    for (b = 0; b < nbits; b++) {
        double f0, s, emph;
        if (bits[b] == 0) nrzi ^= 1;
        f0 = nrzi ? 1200.0 : 2200.0;
        while (bitpos < spb) {
            phase += 2 * M_PI * f0 / 9600.0;
            s = sin(phase);
            if (!nrzi) s *= pow(10, c->twist_db / 20);
            emph = c->preemph ? s - 0.8 * prev : s;   /* crude +6 dB/oct */
            prev = s;
            adc_put(rc_step(c->amp * emph + c->noise * grand() * 2.6));
            bitpos += 1;
        }
        bitpos -= spb;
    }
    for (i = 0; i < 200; i++) adc_put(0);
}

static void write_wav(const char *path)
{
    FILE *w = fopen(path, "wb");
    uint32_t n = nadc * 2u, v;
    unsigned i;
    if (!w) return;
#define LE32(x) do { v = (x); fputc((int)(v & 255), w); fputc((int)(v >> 8 & 255), w); fputc((int)(v >> 16 & 255), w); fputc((int)(v >> 24), w); } while (0)
#define LE16(x) do { v = (x); fputc((int)(v & 255), w); fputc((int)(v >> 8 & 255), w); } while (0)
    fwrite("RIFF", 1, 4, w); LE32(36 + n); fwrite("WAVEfmt ", 1, 8, w);
    LE32(16); LE16(1); LE16(1); LE32(9600); LE32(19200); LE16(2); LE16(16);
    fwrite("data", 1, 4, w); LE32(n);
    for (i = 0; i < nadc; i++) LE16((uint16_t)(int16_t)((adc[i] - 512) * 32));
    fclose(w);
}

static unsigned decode(void)
{
    unsigned i, got0;
    afsk_init(&D);
    got0 = D.st.frames;
    for (i = 0; i < nadc; i++) afsk_sample(&D, adc[i]);
    return D.st.frames - got0;
}

static unsigned run(const struct chan *c, int frames, int quiet_bits)
{
    synth(c, frames, quiet_bits);
    return decode();
}

static int check(const char *name, const struct chan *c, int frames, int floor_pct)
{
    unsigned got = run(c, frames, 37);
    const char *dir = getenv("APRSRX_WAV_DIR");
    if (dir) {
        char path[512], *q;
        snprintf(path, sizeof path, "%s/%s.wav", dir, name);
        for (q = path + strlen(dir) + 1; *q; q++) if (*q == ' ' || *q == ',' || *q == '%' || *q == '(' || *q == ')') *q = '_';
        write_wav(path);
    }
    int pct = (int)(100 * got / (unsigned)frames);
    printf("  %-34s %3u/%-3d (%3d%%, floor %3d%%)  crc_bad %u flags %u\n",
           name, got, frames, pct, floor_pct, D.st.crc_bad, D.st.flags);
    return pct >= floor_pct ? 0 : 1;
}

/* Scenarios. Floors are set a little under the measured baseline so the test
 * catches a regression without failing on one unlucky frame; the tap ones are
 * tuned to what real traffic looks like on this tap (a 150 LSB sender arrives
 * at the ADC at ~25 LSB peak, a weak one at ~5). */
struct scen { const char *name; struct chan c; int frames; int floor_pct; };

static const struct scen scenes[] = {
    /* measured tap channel: the default model */
    { "tap clean, amp 150",          { 1200, 150, 0, 0,  0, CHAN_TAP, 0 }, 40, 95 },
    { "tap clean, amp 50",           { 1200,  50, 0, 0,  0, CHAN_TAP, 0 }, 40, 90 },
    { "tap clean, amp 40",           { 1200,  40, 0, 0,  0, CHAN_TAP, 0 }, 40, 80 },
    { "tap amp 25 (quantisation edge)", { 1200, 25, 0, 0, 0, CHAN_TAP, 0 }, 40,  0 },
    { "tap space -6 dB (RC twist)",  { 1200, 150, 0, 0, -6, CHAN_TAP, 0 }, 40, 95 },
    { "tap space +6 dB",             { 1200, 150, 0, 0,  6, CHAN_TAP, 0 }, 40, 95 },
    { "tap pre-emphasised sender",   { 1200, 150, 0, 1,  0, CHAN_TAP, 0 }, 40, 95 },
    { "tap baud -1%",                { 1188, 150, 0, 0,  0, CHAN_TAP, 0 }, 40, 95 },
    { "tap baud +1%",                { 1212, 150, 0, 0,  0, CHAN_TAP, 0 }, 40, 95 },
    { "tap amp 150, junk x3",        { 1200, 150, 0, 0,  0, CHAN_TAP, 3.0 }, 40, 90 },
    { "tap amp 150, junk x9 (busy)", { 1200, 150, 0, 0,  0, CHAN_TAP, TAPN_BUSY_X }, 40,  0 },
    { "tap amp 50, +1%, pre-emph",   { 1212,  50, 0, 1,  0, CHAN_TAP, 0 }, 40, 70 },
    /* legacy white channel, kept as named scenarios for comparability */
    { "white clean, 150 LSB",        { 1200, 150, 0, 0,  0, CHAN_WHITE, 0 }, 40, 100 },
    { "white clean, 25 LSB",         { 1200,  25, 0, 0,  0, CHAN_WHITE, 0 }, 40,  95 },
    { "white baud -1%",              { 1188, 150, 0, 0,  0, CHAN_WHITE, 0 }, 40, 100 },
    { "white baud +1%",              { 1212, 150, 0, 0,  0, CHAN_WHITE, 0 }, 40, 100 },
    { "white pre-emphasised",        { 1200, 150, 0, 1,  0, CHAN_WHITE, 0 }, 40, 100 },
    { "white space -6 dB",           { 1200, 150, 0, 0, -6, CHAN_WHITE, 0 }, 40,  95 },
    { "white space +6 dB",           { 1200, 150, 0, 0,  6, CHAN_WHITE, 0 }, 40,  95 },
    { "white noise sigma 8",         { 1200, 150, 8, 0,  0, CHAN_WHITE, 0 }, 40,  95 },
    { "white noise sigma 12",        { 1200, 150, 12, 0, 0, CHAN_WHITE, 0 }, 40,  80 },
    { "white noise sigma 16",        { 1200, 150, 16, 0, 0, CHAN_WHITE, 0 }, 40,  40 },
    { "white noise 12, space -6 dB", { 1200, 150, 12, 0, -6, CHAN_WHITE, 0 }, 40, 60 },
    { "white noise 12, +1%, pre-emph", { 1212, 150, 12, 1, 0, CHAN_WHITE, 0 }, 40, 60 },
};

/* Investigation gridded A/B (APRSRX_MATRIX=1): amplitude, noise x twist and
 * baud-error grids, 20 frames each. Every run is deterministic, so two builds
 * given the same scenario list see identical ADC samples — this is the offline
 * half of the plan's paired decode (notes/APRS-RX.md). */
static void matrix(void)
{
    static const int amps[] = { 10, 15, 25, 50, 150 };
    static const int sig[] = { 0, 8, 12, 16 };
    struct chan m;
    int i, t, b;

    for (i = 0; i < 5; i++) {
        m = (struct chan){ 1200, amps[i], 0, 0, 0, 0, 0 };
        printf("amp %3d sigma 0            %2u/20\n", amps[i], run(&m, 20, 37));
    }
    for (i = 0; i < 4; i++)
        for (t = -9; t <= 9; t += 3) {
            m = (struct chan){ 1200, 150, sig[i], 0, t, 0, 0 };
            printf("sigma %2d twist %+d        %2u/20\n", sig[i], t, run(&m, 20, 37));
        }
    for (b = -24; b <= 24; b += 6) {
        m = (struct chan){ 1200 + b, 150, 10, 1, -3, 0, 0 };
        printf("baud %+4d sigma 10 preemph %2u/20\n", b, run(&m, 20, 37));
    }
}

/* Independent transmitter model. Sample the same three RC nodes every
 * 16 Euler steps (38400/s). No live discriminator capture is implied. */
static int test_g3ruh(void)
{
    uint8_t f[128];
    unsigned trial, recovered=0;
    for (trial=0;trial<18;++trial) {
        unsigned n=make_frame(f,(int)trial), level=0, history=0, k, phase=trial%16;
        double a=0,b=0,c=0, t=0;
        double rate=1.0+((int)(trial%3)-1)*0.001;
        if (trial>=16) f[25]^=1; /* bad FCS */
        nbits=0;
        frame_bits(f,n,32,5);
        afsk_init(&D);
        for (k=0;k<nbits;++k) {
            unsigned symbol;
            level ^= !bits[k];
            symbol = level ^ ((history>>11)&1u) ^ ((history>>16)&1u);
            history=(history<<1)|symbol;
            while (t<k+1) {
                double input=(symbol ^ (trial&1)) ? 160 : -160;
                double dt=1.0/(9600*64);
                double i=(input-a)/10000, h=(a-b)/100000, l=(b-c)/1000;
                a+=dt*(i-h)/10e-9;
                b+=dt*(h-l)/1e-9;
                c+=dt*l/4.7e-9;
                if (++phase==16) {
                    g3ruh_sample(&D,(int)lrint(512+c));
                    phase=0;
                }
                t+=rate/64;
            }
        }
        afsk_change_modem(&D); /* preserve output across a profile switch */
        if (trial>=16) {
            if (D.wr || !D.st.crc_bad) return 1;
        } else if (D.wr==1 && D.slot[0].len==n-2 && !memcmp(D.slot[0].data,f,n-2)) ++recovered;
    }
    printf("G3RUH RC model: %u/16, both invalid frames rejected\n",recovered);
    return recovered!=16;
}

/* AIS: published messages with known answers, then a whole transmitter: 24-bit training, flag, NRZI, GMSK
 * (BT 0.4, +-2.4 kHz) through the same RC nodes, with receiver noise before, during and after each burst. */
static unsigned armor(const char *s, uint8_t *out)
{
    unsigned n = 0, v;
    memset(out, 0, 64);
    for (; *s; ++s) {
        v = (unsigned)*s - 48u; if (v > 40u) v -= 8u;
        for (int i = 5; i >= 0; --i, ++n) if (v >> i & 1u) out[n / 8] |= (uint8_t)(0x80u >> (n % 8));
    }
    return n / 8;
}
static int ais_is(const char *text, const char *want)
{
    uint8_t m[64], f[AIS_WRAPPED_MAX + 1];
    unsigned n = ais_to_aprs(m, armor(text, m), f);
    f[n] = 0;
    if (n < 24 || !ais_frame(f, n) || strcmp((char *)f + 23, want)) { printf("FAIL AIS %s\n     want %s\n", n ? (char *)f + 23 : "nothing", want); return 1; }
    return 0;
}
static unsigned ais_burst(const uint8_t *m, unsigned n, double noise, double ppm, unsigned lead)
{
    static uint8_t sym[2048]; static double wave[2048 * 16];
    uint8_t f[70]; unsigned i, k, ones = 0, count = 0, level = 0, bits_ = 0; uint16_t c;
    memcpy(f, m, n); c = afsk_crc(f, n); f[n] = (uint8_t)c; f[n + 1] = (uint8_t)(c >> 8);
    #define PUT(b) do { level ^= !(b); sym[count++] = (uint8_t)level; } while (0)
    for (i = 0; i < 24; i++) PUT(i & 1);
    for (i = 0; i < 8; i++) PUT(0x7e >> i & 1);
    for (i = 0; i < 8 * (n + 2); i++) { unsigned b = f[i / 8] >> (i % 8) & 1u; PUT(b); ones = b ? ones + 1 : 0; if (ones == 5) { PUT(0); ones = 0; } }
    for (i = 0; i < 8; i++) PUT(0x7e >> i & 1);
    #undef PUT
    bits_ = count;
    for (i = 0; i < bits_ * 16; i++) {                      /* Gaussian filter, BT 0.4 */
        double y = 0, w = 0;
        for (int j = -24; j <= 24; j++) { double t = j / 16.0, g = exp(-2 * M_PI * M_PI * 0.16 * t * t / log(2)); int at = ((int)i + j) / 16; if ((int)i + j < 0) at = 0; if (at >= (int)bits_) at = (int)bits_ - 1; y += g * (sym[at] ? 1 : -1); w += g; }
        wave[i] = y / w;
    }
    double a = 0, b = 0, l = 0, t = -(double)lead; unsigned phase = 0; uint32_t before = D.wr;
    double held = 0;
    for (k = 0; t < bits_ + 40.0; k++) {
        if (!(k % 4)) held = grand();
        double in = t < 0 || t >= bits_ ? 260 * held : 128 * wave[(unsigned)(t * 16)] + noise * held;
        in = in > 400 ? 400 : in < -400 ? -400 : in;
        double dt = 1.0 / (9600 * 64), ia = (in - a) / 10000, h = (a - b) / 100000, o = (b - l) / 1000;
        a += dt * (ia - h) / 10e-9; b += dt * (h - o) / 1e-9; l += dt * o / 4.7e-9;
        if (++phase == 16) { ais_sample(&D, (int)lrint(512 + l)); phase = 0; }
        t += (1 + ppm * 1e-6) / 64;
    }
    return D.wr - before;
}
static int test_ais(void)
{
    static const char ship[] = "177KQJ5000G?tO`K>RA1wUbN0TKH";
    uint8_t m[64], f[AIS_WRAPPED_MAX]; unsigned n, i, good = 0, rough = 0; int bad = 0;
    bad += ais_is(ship, ")477553000!4734.97N/12220.75Ws051/000Ship moored");
    bad += ais_is("B52K>;h00Fc>jpUlNV@ikwpUoP06", ")338087471!4041.07N/07404.33Ws080/000Boat");
    bad += ais_is("E>kb9O9aS@7PUh10dh19@;0Tah2cWrfP:l?M`00003vP100", ")993692028!3748.34N\\12222.19WNSF OAK BAY BR VAIS E Nav aid");
    n = armor(ship, m);                                                             /* 181 degrees: no position */
    for (i = 0; i < 28; i++) { unsigned at = 61 + i; m[at / 8] = (uint8_t)((m[at / 8] & ~(0x80u >> at % 8)) | ((0x6791AC0u >> (27 - i) & 1u) ? 0x80u >> at % 8 : 0)); }
    if (ais_to_aprs(m, n, f)) { printf("FAIL AIS without a position\n"); bad++; }
    n = armor(ship, m); if (ais_to_aprs(m, 20, f)) { printf("FAIL short AIS accepted\n"); bad++; }
    m[0] = 5 << 2; if (ais_to_aprs(m, n, f)) { printf("FAIL AIS type 5 has no position\n"); bad++; }
    n = armor(ship, m); afsk_init(&D);
    for (i = 0; i < 100; i++) good += ais_burst(m, n, 30, (double)((int)(i % 5) - 2) * 50, 200 + 7 * i);
    if (memcmp(D.slot[0].data + 23, ")477553000!4734.97N/", 20)) { printf("FAIL AIS burst contents\n"); bad++; }
    for (i = 0; i < 100; i++) rough += ais_burst(m, n, 80, 0, 200 + 7 * i);
    printf("AIS: known messages, %u/100 bursts, %u/100 with heavy noise, %u bad checksums\n", good, rough, D.st.crc_bad);
    if (good < 98) bad++;
    { unsigned was = D.wr; for (i = 0; i < 38400u * 60u; i++) ais_sample(&D, (int32_t)(512 + 80 * grand()));
      printf("AIS: %u false reports in 60 s of noise\n", D.wr - was); if (D.wr != was) bad++; }
    return bad;
}

int main(void)
{
    if (test_g3ruh()) return 1;
    if (test_ais()) return 1;
    if (getenv("APRSRX_MATRIX")) { matrix(); return 0; }
    if (getenv("APRSRX_SWEEP")) {   /* twist sweep, for tuning */
        int t; struct chan c0;
        for (t = -9; t <= 9; t += 3) {
            c0 = (struct chan){ 1200, 150, 0, 0, t, 0, 0 };
            printf("twist %+d dB: %u/20\n", t, run(&c0, 20, 37));
        }
        return 0;
    }
    int bad = 0;
    unsigned k;

    /* CRC known answer: "123456789" -> 0x906E */
    if (afsk_crc((const uint8_t *)"123456789", 9) != 0x906E) { printf("FAIL crc\n"); return 1; }
    if (getenv("APRSRX_CHAN")) opt_model = strcmp(getenv("APRSRX_CHAN"), "white") ? CHAN_TAP : CHAN_WHITE;
    if (getenv("APRSRX_TAP")) opt_tap = atof(getenv("APRSRX_TAP"));

    printf("aprsrx demod: channel %s%s\n",
           opt_model == CHAN_TAP ? "tap (measured idle spectrum)" : "white (legacy)",
           opt_model == CHAN_TAP ? "" : " + random-walk wander");
    for (k = 0; k < sizeof scenes / sizeof scenes[0]; k++) {
        struct chan c = scenes[k].c;
        if (!c.model) c.model = opt_model;
        bad += check(scenes[k].name, &c, scenes[k].frames, scenes[k].floor_pct);
    }

    /* robustness: pure noise must not produce CRC-good frames */
    {
        unsigned i;
        afsk_init(&D);
        for (i = 0; i < 9600u * 60u; i++) afsk_sample(&D, (int32_t)(512 + 80 * grand()));
        printf("  60 s of noise: %u false frames\n", D.st.frames);
        if (D.st.frames) bad++;
    }
    /* a gap reset mid-frame drops only that frame */
    {
        afsk_init(&D);
        afsk_reset_link(&D);
        if (D.olen != -1) bad++;
    }
    printf(bad ? "aprsrx: FAIL (%d)\n" : "aprsrx: all scenarios pass\n", bad);
    return bad ? 1 : 0;
}
