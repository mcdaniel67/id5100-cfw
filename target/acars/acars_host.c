/* Laptop decoder: signed 16-bit little-endian mono audio on stdin, one JSON
 * object per decoded message on stdout.
 *   arecord -q -f S16_LE -c1 -r48000 | acars_host            (48 kHz, default)
 *   acars_host --rate 9600 --bad < capture.raw
 *   acars_host --rate 9600 --eq 500 < an11.raw   (AN11-style tilted audio)
 * 48 kHz input is decimated by 5 with a boxcar (nulls at the 9.6 kHz images);
 * ACARS audio content stays below ~3 kHz. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "acars.h"

static void json_str(const char *key, const char *s, int comma)
{
    printf("\"%s\":\"", key);
    for (; *s; ++s) {
        if (*s == '"' || *s == '\\') putchar('\\');
        putchar(*s);
    }
    printf("\"%s", comma ? "," : "");
}

static void sink(void *ctx, const struct acars_msg *m)
{
    const struct acars_rx *rx = ctx;
    printf("{\"t\":%.2f,", rx->n / (double)ACARS_FS);
    printf("\"mode\":\"%c\",\"ack\":\"%c\",\"block\":\"%c\",", m->mode, m->ack, m->block);
    json_str("reg", m->reg, 1);
    json_str("label", m->label, 1);
    json_str("msgno", m->msgno, 1);
    json_str("flight", m->flight, 1);
    json_str("text", m->text, 1);
    printf("\"downlink\":%s,\"crc_ok\":%s,\"parity_errors\":%u,\"encoding\":%u}\n",
           m->downlink ? "true" : "false", m->crc_ok ? "true" : "false",
           m->parity_errors, m->encoding);
    fflush(stdout);
}

int main(int argc, char **argv)
{
    static struct acars_rx rx;
    unsigned rate = 48000, factor, have = 0;
    int i;
    long sum = 0;
    unsigned char b[2];
    acars_init(&rx, sink, &rx);
    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--rate") && i + 1 < argc) rate = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--bad")) rx.emit_bad = 1;
        else if (!strcmp(argv[i], "--eq") && i + 1 < argc) {   /* undo a 2-pole RC tilt at HZ */
            rx.eq_stages = 2;
            rx.eq_a = (int32_t)lround(32768.0 * exp(-2.0 * M_PI * atof(argv[++i]) / ACARS_FS));
        }
        else { fprintf(stderr, "usage: %s [--rate 48000|9600] [--bad] [--eq HZ]\n", argv[0]); return 2; }
    }
    if (rate % ACARS_FS) { fprintf(stderr, "rate must be a multiple of %u\n", ACARS_FS); return 2; }
    factor = rate / ACARS_FS;
    while (fread(b, 1, 2, stdin) == 2) {
        sum += (int16_t)(b[0] | b[1] << 8);
        if (++have == factor) {
            acars_sample(&rx, (int16_t)(sum / (long)factor));
            sum = 0; have = 0;
        }
    }
    fprintf(stderr, "acars_host: %.1f s, %u good frames, %u candidate frames rejected\n",
            rx.n / (double)ACARS_FS, rx.frames, rx.crc_bad);
    return 0;
}
