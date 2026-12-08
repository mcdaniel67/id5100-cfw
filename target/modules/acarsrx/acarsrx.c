/* In-radio ACARS receive: RAM module (RMOD: page + tick). Experiment.
 *
 * Sampler, all hardware nobody else drives (notes/ACARS.md):
 *   CMT3 compare @ 9600 Hz --CMI3 (vec 31)--> DTC: byte 0xE3 -> AD2.ADCSR
 *     (ADST|ADIE|CH3 = AN11, band A discriminator node; same value aprsrx uses)
 *   AD2 conversion end --ADI2 (vec 100)--> DTC: ADDRD word -> 256-word ring
 * Both DTC records use repeat mode with DISEL=0: the counter reloads instead
 * of reaching 0, so ISELR stays 01b and no CPU interrupt is ever requested
 * (RX610 HW manual 13.4.4, 10.4.3). IPR stays 0 as a second guard.
 * DTCVBR must be 4 KB aligned, so the vector table base is this module's own
 * load address 0x1D000; acarsrx.ld places the two vector words at +7Ch, +190h.
 *
 * The tick yields (stops everything it started) when:
 *   - any transmit is active (AD2 also carries TX current sense; aprsrx rule),
 *   - the integrated APRS receiver owns AD2 (CMT2 running, DMAC2/3 enabled or
 *     ISELR100 = DMAC), or band A sits on 144.390 MHz where it will,
 *   - ctl is cleared from the host (tools/acars/inradio.py stop).
 * Stop it before unloading: the DTC keeps reading this image's vector table.
 * tools/dbg.py load/unload refuse while DTCST is set. */
#include <stdint.h>
#include "../../acars/acars.h"
#include "../../ui/layout.h"
#include "acarsrx.h"

#ifdef ACARSRX_HOST_TEST
extern uint8_t acarsrx_test_io[];
extern uint32_t acarsrx_test_dev(const volatile void *p);
#define IO8(a)  (*(volatile uint8_t *)(acarsrx_test_io + (a)))
#define IO16(a) (*(volatile uint16_t *)(acarsrx_test_io + (a)))
#define IO32(a) (*(volatile uint32_t *)(acarsrx_test_io + (a)))
#define DEV(p)  acarsrx_test_dev(p)
static uint32_t irq_off(void) { return 0; }
static void irq_restore(uint32_t psw) { (void)psw; }
#else
#define IO8(a)  (*(volatile uint8_t *)(uintptr_t)(a))
#define IO16(a) (*(volatile uint16_t *)(uintptr_t)(a))
#define IO32(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define DEV(p)  ((uint32_t)(uintptr_t)(p))
static uint32_t irq_off(void)
{
    uint32_t psw;
    __asm__ volatile("mvfc psw, %0\n\tclrpsw i" : "=r"(psw) :: "memory");
    return psw;
}
static void irq_restore(uint32_t psw)
{
    if (psw & (1u << 16)) __asm__ volatile("setpsw i" ::: "memory");
}
#endif

/* Per-sample transfer records, full-address mode, big-endian data area
 * (manual figure 13.2 / 13.16): MRA MRB 00 00 | SAR | DAR | CRA CRB. */
struct dtc_rec { uint8_t mra, mrb; uint16_t reserved; uint32_t sar, dar; uint16_t cra, crb; };

static struct dtc_rec rec_cmi3 __attribute__((aligned(4)));
static struct dtc_rec rec_adi2 __attribute__((aligned(4)));
static volatile uint16_t ring[ACARSRX_RING] __attribute__((aligned(4)));
static uint8_t adcsr_value;

#ifndef ACARSRX_HOST_TEST
__attribute__((section(".dtcv31"), used)) const uint32_t dtc_vector_cmi3 = (uint32_t)&rec_cmi3;
__attribute__((section(".dtcv100"), used)) const uint32_t dtc_vector_adi2 = (uint32_t)&rec_adi2;
#endif

struct acarsrx_state acarsrx = {
    .magic = ACARSRX_MAGIC, .ctl = 1, .eq_stages = ACARSRX_EQ_STAGES, .eq_a = ACARSRX_EQ_A
};
static struct acars_rx rx;
static uint16_t rd;
static uint8_t running;
static uint8_t dtc_was_stopped;

static uint8_t low8(uint32_t a)          /* small stock RAM addresses, as aprsrx */
{
#ifdef ACARSRX_HOST_TEST
    return IO8(a);
#else
    __asm__ volatile("" : "+r"(a));
    return *(volatile uint8_t *)(uintptr_t)a;
#endif
}
static uint32_t low32(uint32_t a)
{
#ifdef ACARSRX_HOST_TEST
    return IO32(a);
#else
    __asm__ volatile("" : "+r"(a));
    return *(volatile uint32_t *)(uintptr_t)a;
#endif
}

static unsigned blocker(void)
{
    uint32_t hz = low32(BAND_A_HZ);
    if ((IO8(TX_PATH) & 0x80u) || (low8(TX_KEY_B0) & 0x80u) || (low8(TX_KEY_B1) & 0x80u))
        return ACARSRX_WAIT_TX;
    if ((IO16(CMSTR1) & 1u) || (IO8(D2C + 7) & 1u) || (IO8(D3C + 7) & 1u) || IO8(ISELR100) == 2u)
        return ACARSRX_WAIT_APRS_RX;
    if (hz >= 144389000u && hz <= 144391000u)
        return ACARSRX_WAIT_APRS_RX;
    if ((IO8(DTCST) & 1u) && !running)
        return ACARSRX_WAIT_DTC_BUSY;      /* someone else started the DTC */
    return 0;
}

void acarsrx_stop(void)
{
    uint32_t psw = irq_off();
    IO16(CMSTR1) = (uint16_t)(IO16(CMSTR1) & ~2u);      /* no more conversion starts */
    IO8(IER03) = (uint8_t)(IO8(IER03) & ~0x80u);
    IO8(ISELR031) = 0;
    IO8(IR031) = 0;
    if (IO8(ISELR100) == 1u) {                          /* only undo our own routing */
        IO8(IER0C) = (uint8_t)(IO8(IER0C) & ~0x10u);
        IO8(ISELR100) = 0;
        IO8(IR100) = 0;
    }
    IO8(DTCST) = 0;                                     /* manual: before module stop */
    if (dtc_was_stopped) IO32(MSTPCRA) |= MSTPA27;      /* stock keeps the DTC unclocked */
    dtc_was_stopped = 0;
    irq_restore(psw);
    running = 0;
}

static void start(void)
{
    uint32_t psw;
    adcsr_value = ADCSR_VAL;
    rec_cmi3.mra = 0x40u;                 /* repeat, byte, source fixed */
    rec_cmi3.mrb = 0x00u;                 /* no chain, DISEL 0, dest fixed */
    rec_cmi3.reserved = 0;
    rec_cmi3.sar = DEV(&adcsr_value);
    rec_cmi3.dar = AD2_ADCSR;
    rec_cmi3.cra = 0x0000u;               /* CRAH = CRAL = 0: 256 per round */
    rec_cmi3.crb = 0;
    rec_adi2.mra = 0x50u;                 /* repeat, word, source fixed */
    rec_adi2.mrb = 0x08u;                 /* DTS 0: destination is the repeat area, +2 */
    rec_adi2.reserved = 0;
    rec_adi2.sar = AD2_ADDRD;
    rec_adi2.dar = DEV(ring);
    rec_adi2.cra = 0x0000u;
    rec_adi2.crb = 0;
    acars_init(&rx, 0, 0);
    rx.eq_stages = acarsrx.eq_stages;
    rx.eq_a = acarsrx.eq_a;
    rx.sink = acarsrx_sink;
    rd = 0;

    psw = irq_off();
    /* Stock leaves the DTC in module stop (MSTPCRA b27 read 1 on the bench,
     * 2026-12-07); a stopped DTC ignores requests. Clock it, restore on stop. */
    dtc_was_stopped = (IO32(MSTPCRA) & MSTPA27) != 0;
    IO32(MSTPCRA) &= ~MSTPA27;
    IO8(DTCCR) = 0;                       /* RRS 0: always read the records */
    IO8(DTCADMOD) = 0;                    /* full-address mode */
    IO32(DTCVBR) = ACARSRX_VECTOR_BASE;
    IO8(IR031) = 0;
    IO8(IR100) = 0;
    IO8(ISELR031) = 1;                    /* CMI3 -> DTC */
    IO8(ISELR100) = 1;                    /* ADI2 -> DTC */
    IO8(IER03) = (uint8_t)(IO8(IER03) | 0x80u);
    IO8(IER0C) = (uint8_t)(IO8(IER0C) | 0x10u);
    IO8(DTCST) = 1;
    IO32(MSTPCRA) &= ~MSTPA14;
    irq_restore(psw);

    IO16(CMCR3) = CMCR_VAL;
    IO16(CMCOR3) = CMCOR_VAL;
    IO16(CMCNT3) = 0;
    IO16(CMSTR1) = (uint16_t)(IO16(CMSTR1) | 2u);
    running = 1;
    ++acarsrx.starts;
}

static int ours_intact(void)
{
    return (IO16(CMSTR1) & 2u) && IO8(ISELR031) == 1u && IO8(ISELR100) == 1u &&
        (IO8(DTCST) & 1u) && IO32(DTCVBR) == ACARSRX_VECTOR_BASE && !(IO8(DTCCR) & 1u);
}

static void level(int32_t s)
{
    static int32_t sum, dev, lo = 0x7fff, hi;
    static uint16_t n;
    int32_t d = s - acarsrx.lvl_mean;
    sum += s; dev += d < 0 ? -d : d;
    if (s < lo) lo = s;
    if (s > hi) hi = s;
    if (++n == 1024u) {
        acarsrx.lvl_mean = (uint16_t)(sum >> 10);
        acarsrx.lvl_dev = (uint16_t)(dev >> 10);
        acarsrx.lvl_min = (uint16_t)lo; acarsrx.lvl_max = (uint16_t)hi;
        sum = dev = 0; lo = 0x7fff; hi = 0; n = 0;
    }
}

static void drain(void)
{
    uint16_t wr = (uint16_t)(((rec_adi2.dar - DEV(ring)) >> 1) & (ACARSRX_RING - 1u));
    unsigned budget = ACARSRX_BUDGET;
    uint32_t now = low32(CLOCK_MS);
    if (low32(CLOCK_MAGIC_ADDR) == CLOCK_MAGIC) {
        if (acarsrx.last_ms && (uint32_t)(now - acarsrx.last_ms) > ACARSRX_GAP_MS) ++acarsrx.gaps;
        acarsrx.last_ms = now;
    }
    while (rd != wr && budget--) {
        int32_t s = ring[rd] & 0x3ffu;
        rd = (uint16_t)((rd + 1u) & (ACARSRX_RING - 1u));
        level(s);
        acars_sample(&rx, (int16_t)(s << 5));
        ++acarsrx.samples;
    }
    if (rd != wr) ++acarsrx.behind;
    acarsrx.frames = rx.frames;
    acarsrx.rejected = rx.crc_bad;
}

void tick(void)
{
    unsigned why;
    ++acarsrx.ticks;
    if (!acarsrx.ctl) {
        if (running || (IO8(ISELR031) == 1u)) acarsrx_stop();
        acarsrx.reason = ACARSRX_WAIT_HOST;
        return;
    }
    why = blocker();
    if (why) {
        if (running) acarsrx_stop();
        acarsrx.reason = (uint8_t)why;
        return;
    }
    if (running && !ours_intact()) {      /* something took a resource back */
        acarsrx_stop();
        acarsrx.reason = ACARSRX_WAIT_LOST;
        ++acarsrx.lost;
        return;
    }
    if (!running) { start(); acarsrx.reason = 0; return; }
    acarsrx.reason = 0;
    drain();
}
