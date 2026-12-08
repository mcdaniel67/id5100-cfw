#include "clock.h"
#include "layout.h"

/* RX610 manual R01UH0032EJ0120, ICU tables and CMT chapter 18. Unit 0 has
 * a different module-stop bit from RX's unit 1. PCLK/512 = 96000 Hz;
 * 960 counts -> 100 Hz. CMCR bit 7 is reserved and must be written as 1. */
#define MSTPCRA 0x80010u
#define MSTPA15 (1u << 15)
#define CMSTR0 0x88000u
#define CMCR0  0x88002u
#define CMCNT0 0x88004u
#define CMCOR0 0x88006u
#define CMCR1  0x88008u
#define IR028  0x8701cu
#define SEL028 0x8711cu
#define IER03  0x87203u
#define IPR04  0x87304u
#define CONTROL 0x00c3u
#define COMPARE 959u
#define PRIORITY 2u
#define POOL_ARM 0x1c000u
#define POOL_MAGIC 0x4e49374fu
#define TXPATH 0x12422u
#define TXSEQ  0x11fddu

#ifdef SERVICE_CLOCK_HOST_TEST
extern uint8_t clock_test_ram[0x90000];
extern unsigned clock_test_vector_ok;
#define R8(a)  (*(uint8_t *)(clock_test_ram + (a)))
#define R16(a) (*(uint16_t *)(clock_test_ram + (a)))
#define R32(a) (*(uint32_t *)(clock_test_ram + (a)))
#define STATE ((volatile struct aprs_clock_state *)(clock_test_ram + APRS_CLOCK_ADDR))
static uint32_t lock(void) { return 0; }
static void unlock(uint32_t psw) { (void)psw; }
static int vector_ok(void) { return clock_test_vector_ok; }
extern unsigned clock_test_resets;
static void deadman_reset(void) { ++clock_test_resets; }
#else
#define R8(a)  (*(volatile uint8_t *)(a))
#define R16(a) (*(volatile uint16_t *)(a))
#define R32(a) (*(volatile uint32_t *)(a))
#define STATE ((volatile struct aprs_clock_state *)APRS_CLOCK_ADDR)
static uint32_t lock(void)
{
    uint32_t psw;
    __asm__ volatile("mvfc psw, %0\n\tclrpsw i" : "=r"(psw) :: "memory");
    return psw;
}
static void unlock(uint32_t psw)
{
    if (psw & (1u << 16)) __asm__ volatile("setpsw i" ::: "memory");
}
static int vector_ok(void)
{
    /* Read only. Never modify the resident table or protected descriptor. */
    return R32(0xffffbfecu) == 0xfff00000u &&
           R32(0xfff00070u) == (uint32_t)&aprs_clock_irq;
}
static void deadman_reset(void) __attribute__((noreturn));
static void deadman_reset(void)
{
    /* The hardware-proven watchdog one-shot from util/update-entry.c
     * (TCSR=FF watchdog mode, TCNT=FE, RSTE), without its 8C289 update
     * request, so the radio reboots normally. Stock FFF6438C does the same. */
    __asm__ volatile("clrpsw i" ::: "memory");
    R16(0x88028u) = 0xa5ffu;
    R16(0x88028u) = 0x5afeu;
    R16(0x8802au) = 0x5a5fu;
    for (;;) { }
}
#endif

static int platform_ok(void) { return R32(POOL_ARM) == POOL_MAGIC; }

int aprs_clock_start(void)
{
    volatile struct aprs_clock_state *s = STATE;
    uint32_t psw = lock();
    /* Front-panel reboot clears the CMT registers but can retain our ICU
     * enable/priority. Recognize only that exact quiescent reset signature,
     * with this image's own handler still installed, before releasing it. */
    if (platform_ok() && vector_ok() && !(R16(CMSTR0) & 3u) &&
        !(R16(CMCR0) & 0x43u) && !(R16(CMCR1) & 0x40u) &&
        !R16(CMCNT0) && !R16(CMCOR0) &&
        (R8(IER03) & 0x10u) && R8(IPR04) == PRIORITY && !R8(SEL028)) {
        R8(IER03) &= (uint8_t)~0x10u;
        R8(IPR04) = 0;
        R8(IR028) = 0;
    }
    /* Refuse an already-owned unit/IRQ, including CMT1 in the same unit.
     * No hardware write occurs on these refusal paths. */
    if (!platform_ok() || !vector_ok() ||
        (R16(CMSTR0) & 3u) || (R8(IER03) & 0x10u) || (R8(IR028) & 1u) ||
        (R16(CMCR0) & 0x40u) || (R16(CMCR1) & 0x40u) ||
        R8(IPR04) != 0 || R8(SEL028) != 0) {
        unlock(psw);
        return 0;
    }
    s->magic = 0;
    s->ms = 0;
    s->saved_control = R16(CMCR0);
    s->saved_count = R16(CMCNT0);
    s->saved_compare = R16(CMCOR0);
    s->saved_priority = R8(IPR04);
    s->saved_select = R8(SEL028);
    s->module_was_stopped = R32(MSTPCRA) & MSTPA15;
    s->since_heartbeat = 0;
    s->max_gap = 0;
    s->max_keyed_gap = 0;
    R32(MSTPCRA) &= ~MSTPA15;
    R16(CMCR0) = CONTROL;
    R16(CMCNT0) = 0;
    R16(CMCOR0) = COMPARE;
    R8(IR028) = 0;
    R8(SEL028) = 0; /* CPU, not DMAC */
    R8(IPR04) = PRIORITY;
    R8(IER03) |= 0x10u;
    s->magic = APRS_CLOCK_MAGIC;
    R16(CMSTR0) |= 1u;
    unlock(psw);
    return 1;
}

void aprs_clock_irq(void)
{
    volatile struct aprs_clock_state *s = STATE;
    unsigned gap, keyed;
    if (!platform_ok() || s->magic != APRS_CLOCK_MAGIC) return;
    s->ms += APRS_CLOCK_PERIOD_MS;
    gap = s->since_heartbeat;
    if (gap < 0xffffu) s->since_heartbeat = (uint16_t)++gap;
    keyed = (R8(TXPATH) & 0x80u) || R8(TXSEQ);
    if (gap > s->max_gap) s->max_gap = (uint16_t)gap;
    if (keyed && gap > s->max_keyed_gap) s->max_keyed_gap = (uint16_t)gap;
    /* A hung main loop holds the stock TX request (bench, 2026-12-08), and
     * nothing in stock resets MAIN. Interrupts must still be enabled for this
     * to run; a hang with interrupts masked is not covered. */
    if (keyed && gap >= APRS_DEADMAN_TICKS) deadman_reset();
}

void aprs_clock_heartbeat(void)
{
    if (platform_ok() && STATE->magic == APRS_CLOCK_MAGIC) STATE->since_heartbeat = 0;
}

int aprs_clock_read(uint32_t *now_ms)
{
    uint32_t psw = lock();
    int valid = platform_ok() && STATE->magic == APRS_CLOCK_MAGIC && vector_ok() &&
        !(R32(MSTPCRA) & MSTPA15) && (R16(CMSTR0) & 1u) &&
        (R16(CMCR0) & 0x43u) == (CONTROL & 0x43u) && R16(CMCOR0) == COMPARE &&
        (R8(IER03) & 0x10u) && R8(IPR04) == PRIORITY && R8(SEL028) == 0;
    if (valid) *now_ms = STATE->ms; /* 10 ms resolution, modulo uint32 */
    unlock(psw);
    return valid;
}

void aprs_clock_stop(void)
{
    volatile struct aprs_clock_state *s = STATE;
    uint32_t psw = lock();
    if (!platform_ok() || s->magic != APRS_CLOCK_MAGIC) { unlock(psw); return; }
    s->magic = 0;
    R16(CMSTR0) &= (uint16_t)~1u;
    R8(IER03) &= (uint8_t)~0x10u;
    R8(IR028) = 0;
    R16(CMCR0) = (uint16_t)(s->saved_control | 0x80u);
    R16(CMCNT0) = s->saved_count;
    R16(CMCOR0) = s->saved_compare;
    R8(IPR04) = s->saved_priority;
    R8(SEL028) = s->saved_select;
    /* A new CMT1 owner must not lose its module clock. */
    if (s->module_was_stopped && !(R16(CMSTR0) & 3u)) R32(MSTPCRA) |= MSTPA15;
    unlock(psw);
}
