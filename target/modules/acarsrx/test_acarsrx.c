/* Host test: acarsrx register sequences against a fake I/O space, every
 * yield path, other owners' bits left alone, and synthetic ACARS audio pushed
 * through the ring as 10-bit ADC samples the way the DTC would write them. */
#define main acars_synth_main
#include "../../acars/test_acars.c"
#undef main
#include "acarsrx.c"
#include "page.c"
#include <stddef.h>

uint8_t acarsrx_test_io[0x90000];
uint32_t acarsrx_test_dev(const volatile void *p) { return (uint32_t)(uintptr_t)p; }

#define R8(a) acarsrx_test_io[a]
#define R16(a) (*(uint16_t *)(acarsrx_test_io + (a)))
#define R32(a) (*(uint32_t *)(acarsrx_test_io + (a)))

static void io_reset(void)
{
    memset(acarsrx_test_io, 0, sizeof acarsrx_test_io);
    R32(BAND_A_HZ) = 131550000u;            /* airband */
    R32(MSTPCRA) = 0xffffffffu;             /* everything in module stop */
    R8(IER03) = 0x50u;                      /* CMI0 (clock) + CMI2 enables owned by others */
    R8(IER0C) = 0x0fu;
    R32(CLOCK_MAGIC_ADDR) = CLOCK_MAGIC;
    running = 0;
    memset(&acarsrx, 0, sizeof acarsrx);
    acarsrx.magic = ACARSRX_MAGIC; acarsrx.ctl = 1;
    acarsrx.eq_stages = ACARSRX_EQ_STAGES; acarsrx.eq_a = ACARSRX_EQ_A;
}

static void assert_idle(void)
{
    assert(!(R16(CMSTR1) & 2u) && R8(ISELR031) == 0 && !(R8(IER03) & 0x80u));
    assert(R8(DTCST) == 0 && !running);
    assert(R32(MSTPCRA) & MSTPA27);           /* DTC back in module stop, as stock had it */
}

static void assert_running(void)
{
    assert(running && (R16(CMSTR1) & 2u) && R16(CMCR3) == 0x0040u && R16(CMCOR3) == 639u);
    assert(R8(ISELR031) == 1 && R8(ISELR100) == 1 && (R8(IER03) & 0x80u) && (R8(IER0C) & 0x10u));
    assert(R8(DTCST) == 1 && R32(DTCVBR) == 0x1d000u && R8(DTCADMOD) == 0 && R8(DTCCR) == 0);
    assert(!(R32(MSTPCRA) & MSTPA14) && !(R32(MSTPCRA) & MSTPA27));
    assert((R32(MSTPCRA) | MSTPA14 | MSTPA27) == 0xffffffffu);         /* nothing else woken */
    assert((R8(IER03) & 0x7fu) == 0x50u && (R8(IER0C) & 0xefu) == 0x0fu);   /* others' bits kept */
    assert(rec_cmi3.mra == 0x40 && rec_cmi3.mrb == 0x00 && rec_cmi3.cra == 0);
    assert(rec_cmi3.sar == DEV(&adcsr_value) && adcsr_value == 0xE3u && rec_cmi3.dar == AD2_ADCSR);
    assert(rec_adi2.mra == 0x50 && rec_adi2.mrb == 0x08 && rec_adi2.cra == 0);
    assert(rec_adi2.sar == AD2_ADDRD && rec_adi2.dar == DEV(ring));
}

static void sequence_test(void)
{
    io_reset();
    tick(); assert_running(); assert(acarsrx.reason == 0 && acarsrx.starts == 1);

    /* Any transmit: everything we started stops, then resumes after. */
    R8(TX_PATH) = 0x80; tick(); assert_idle(); assert(acarsrx.reason == ACARSRX_WAIT_TX);
    assert((R8(IER03) & 0x7fu) == 0x50u && (R8(IER0C) & 0xefu) == 0x0fu);
    R8(TX_PATH) = 0; R8(TX_KEY_B1) = 0x80; tick(); assert_idle();
    R8(TX_KEY_B1) = 0; tick(); assert_running();

    /* The integrated receiver took AD2: never touch its DMAC routing. */
    R16(CMSTR1) |= 1u; R8(ISELR100) = 2; R8(D2C + 7) = 1;
    tick(); assert(acarsrx.reason == ACARSRX_WAIT_APRS_RX && !running);
    assert(R8(ISELR100) == 2 && (R8(IER0C) & 0x10u) && (R16(CMSTR1) & 1u) && R8(D2C + 7) == 1);
    assert(!(R16(CMSTR1) & 2u) && R8(ISELR031) == 0 && R8(DTCST) == 0);
    tick(); tick(); assert(!running && R8(ISELR100) == 2);
    R16(CMSTR1) &= (uint16_t)~1u; R8(ISELR100) = 0; R8(D2C + 7) = 0; R8(IER0C) &= (uint8_t)~0x10u;

    /* Band A on the APRS channel: leave it to the integrated receiver. */
    R32(BAND_A_HZ) = 144390000u; tick(); assert(!running && acarsrx.reason == ACARSRX_WAIT_APRS_RX);
    R32(BAND_A_HZ) = 162550000u; tick(); assert_running();   /* NOAA FM is allowed for checks */

    /* Something cleared our routing behind our back. */
    R8(ISELR100) = 0; tick(); assert_idle(); assert(acarsrx.reason == ACARSRX_WAIT_LOST && acarsrx.lost == 1);
    tick(); assert_running();

    /* Host stop. */
    acarsrx.ctl = 0; tick(); assert_idle(); assert(acarsrx.reason == ACARSRX_WAIT_HOST);
    tick(); assert_idle();

    /* Someone else's DTC: refuse to start, write nothing. */
    io_reset(); R8(DTCST) = 1; R32(DTCVBR) = 0x1c000u;
    tick(); assert(!running && acarsrx.reason == ACARSRX_WAIT_DTC_BUSY);
    assert(R32(DTCVBR) == 0x1c000u && R8(ISELR031) == 0 && !(R16(CMSTR1) & 2u));
}

/* Play audio[] into the ring as the DTC would, ticking every `per_tick` samples. */
static void play(unsigned per_tick, double tilt)
{
    unsigned i, w = 0;
    (void)tilt;
    for (i = 0; i < nsamples; ++i) {
        int32_t s = (audio[i] >> 6) + 512;
        if (s < 0) s = 0;
        if (s > 1023) s = 1023;
        ring[w] = (uint16_t)s;
        w = (w + 1u) & (ACARSRX_RING - 1u);
        rec_adi2.dar = DEV(ring) + 2u * w;
        if (i % per_tick == per_tick - 1u) { R32(CLOCK_MS) += 1; tick(); }
    }
    tick();
}

static void decode_test(void)
{
    struct opts o = base();
    struct ui_frame f;
    char row[PAGE_COLS + 1];

    io_reset(); tick(); assert_running();
    o.amplitude = 12000; o.snr_db = 25; o.tilt_hz = 500;        /* AN11-like path */
    synth(DOWN, 1, &o);
    play(9, 500);
    assert(acarsrx.messages == 1 && acarsrx.frames == 1 && acarsrx.gaps == 0 && !acarsrx.behind);
    assert(!strcmp(acarsrx_msgs[0].flight, "AA0123") && !strcmp(acarsrx_msgs[0].reg, "N123AB"));
    assert(!strcmp(acarsrx_msgs[0].label, "H1") && !strncmp(acarsrx_msgs[0].text, "POS N47.6", 9));
    assert(acarsrx.samples == nsamples && acarsrx.lvl_mean > 400 && acarsrx.lvl_mean < 620);

    acarsrx_draw(&f);
    memcpy(row, f.rows[4], PAGE_COLS); row[PAGE_COLS] = '\0';
    assert(strstr(row, "AA0123 N123AB H1"));

    /* A long stall between ticks is counted, not hidden. */
    R32(CLOCK_MS) += 40; tick();
    assert(acarsrx.gaps == 1);

    /* Without the equalizer the tilted path decodes nothing (documents why it is on). */
    io_reset(); acarsrx.eq_stages = 0; tick(); assert_running();
    synth(DOWN, 1, &o); play(9, 500);
    assert(acarsrx.messages == 0);
}

int main(void)
{
    /* tools/acars/inradio.py reads these layouts: FMT ">IBBBBi9I4HI", 44-byte messages. */
    assert(sizeof(struct acarsrx_state) == 60u && offsetof(struct acarsrx_state, eq_a) == 8u);
    assert(offsetof(struct acarsrx_state, lvl_mean) == 48u && offsetof(struct acarsrx_state, messages) == 56u);
    assert(sizeof(struct acarsrx_msg) == 44u);
    sequence_test();
    decode_test();
    puts("acarsrx: DTC/CMT3 start, TX/APRS-RX/channel/lost/host/foreign-DTC yields, others' bits kept, ring decode with EQ, stall count passed");
    return 0;
}
