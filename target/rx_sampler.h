/* Single RX610 discriminator acquisition engine. Include once in the receiver
 * binding. The coordinator is its sole caller and serializes all transitions.
 * Start and release inline into the binding to preserve RX610 code layout.
 * DMA reads its command byte from the fixed receiver ABI on both builds. */
#ifndef ID5100_RX_SAMPLER_H
#define ID5100_RX_SAMPLER_H
#include <stdint.h>
#define SAMPLER_COMMAND_ADDR 0x0001B706u
#define RING_ADDR  0x0001B800u
#define RING_N     1024u                    /* samples, 16-bit each */
#ifdef APRSRX_MMIO_TEST
extern uint8_t aprsrx_test_mmio[];
#define REG8(a)  (*(volatile uint8_t *)(aprsrx_test_mmio + (a)))
#define REG16(a) (*(volatile uint16_t *)(aprsrx_test_mmio + (a)))
#define REG32(a) (*(volatile uint32_t *)(aprsrx_test_mmio + (a)))
#else
#define REG8(a)  (*(volatile uint8_t *)(a))
#define REG16(a) (*(volatile uint16_t *)(a))
#define REG32(a) (*(volatile uint32_t *)(a))
#endif
#ifdef APRSRX_MMIO_TEST
#define RING ((volatile uint16_t *)(aprsrx_test_mmio + RING_ADDR))
#else
#define RING ((volatile uint16_t *)RING_ADDR)
#endif

#define MSTPCRA   0x00080010u
#define MSTPA14   (1u << 14)                /* CMT unit 1 (CMT2/CMT3) */
#define CMSTR1    0x00088010u
#define CMCR2     0x00088012u
#define CMCNT2    0x00088014u
#define CMCOR2    0x00088016u
#define CMCR_VAL  0x0040u                   /* CMIE, PCLK/8 = 6.144 MHz (PCLK 49.152 MHz, measured) */
#define CMCOR_VAL 639u                      /* /640 -> 9600.000 Hz (319 measured 19200/s live) */

#define D2        0x00082020u               /* DMAC2 CSA/CDA/CBC/MOD */
#define D2R       0x00082220u               /* DMAC2 reload RSA/RDA/RBC */
#define D2C       0x00082410u               /* DMAC2 CRA(32) CRB CRC CRD CRE */
#define D3        0x00082030u
#define D3R       0x00082230u
#define D3C       0x00082418u
#define DMSCNT    0x00082502u

#define IR030     0x0008701Eu
#define IR098     0x00087062u
#define IR100     0x00087064u
#define ISELR030  0x0008711Eu
#define ISELR098  0x00087162u
#define ISELR100  0x00087164u
#define IER03     0x00087203u               /* IEN6 = CMI2 */
#define IER0C     0x0008720Cu               /* IEN2 = ADI0, IEN4 = ADI2 */

#define AD2_ADDRD 0x00088086u
#define AD2_ADCSR 0x00088090u
#define AD0_ADDRA 0x00088040u
#define AD0_ADCSR 0x00088050u
#define AD0_IPR   0x00087344u               /* IPR44 */
#define MSTPA23   (1u << 23)                /* AD0 */
/* Stock's band-A tone ISR (TPU9: TSQL/DTCS/WX alert). Its stop routine, FFF5F414, turns off this interrupt
 * but leaves the timer counting, so TSTRB bit 3 stays set until power-off and says nothing. */
#define IER13     0x00087213u               /* IEN4 = TGI9A */
#define TONE_ISR_ON() (REG8(IER13) & 0x10u)

/* This is the live DMA configuration, independent of a pending UI change. */
static uint8_t sampling_band, sampling_fast;
static uint8_t sampler_active;
static uint8_t ad0_idle_channel;
#define ADCSR_A 0xE3u                       /* b7=1 (manual), ADIE, ADST, CH=3 */
#define ADCSR_B 0xE0u                       /* b7=1 (manual), ADIE, ADST, CH=0 */
#define CBC3_MAX  0x03FFFFFFu

static uint32_t adc_data(unsigned side) { return side ? AD0_ADDRA : AD2_ADDRD; }
static uint32_t adc_csr(unsigned side) { return side ? AD0_ADCSR : AD2_ADCSR; }
static uint32_t adc_request(unsigned side) { return side ? IR098 : IR100; }
static uint32_t adc_route(unsigned side) { return side ? ISELR098 : ISELR100; }
static uint8_t adc_enable(unsigned side) { return side ? 0x04u : 0x10u; }
static uint32_t adc_trigger(unsigned side) { return side ? 0x09u : 0x0Bu; }

static uint32_t irq_off(void)
{
#ifdef APRSRX_MMIO_TEST
    return 0;
#else
    uint32_t psw;
    __asm__ volatile("mvfc psw, %0\n\tclrpsw i" : "=r"(psw) :: "memory");
    return psw;
#endif
}

static void irq_restore(uint32_t psw)
{
#ifdef APRSRX_MMIO_TEST
    (void)psw;
#else
    if (psw & (1u << 16)) __asm__ volatile("setpsw i" ::: "memory");
#endif
}

static void hw_stop(int to_module_stop)
{
    unsigned side = sampling_band;
    uint32_t psw = irq_off();
    REG16(CMSTR1) = (uint16_t)(REG16(CMSTR1) & ~1u);    /* no more ADC starts */
    REG8(D3C + 7) = 0;
    REG8(D2C + 7) = 0;
    REG8(IER03) = (uint8_t)(REG8(IER03) & ~0x40u);
    if (REG8(ISELR030) == 2u) REG8(ISELR030) = 0;
    REG8(IR030) = 0;
    /* AD0 belongs to stock between sessions. Undo our interrupt and any
     * in-flight AN0 start, but leave another channel's stock conversion alone. */
    if (side && (REG8(AD0_ADCSR) & 0x4fu) == 0x40u)
        REG8(AD0_ADCSR) = (uint8_t)(0x80u | ad0_idle_channel);
    if (REG8(adc_route(side)) == 2u) {
        REG8(IER0C) = (uint8_t)(REG8(IER0C) & ~adc_enable(side));
        REG8(adc_route(side)) = 0;
        REG8(adc_request(side)) = 0;
    }
    sampler_active = 0;
    if (to_module_stop) {
        REG16(CMCR2) = 0;
        if (!(REG16(CMSTR1) & 2u))          /* CMT3 shares the unit: leave it powered if in use */
            REG32(MSTPCRA) |= MSTPA14;
    }
    irq_restore(psw);
}

/* AD0 is shared with stock RSSI and tone reads. Use the existing software
 * single-conversion mode. Never set its clock, priority or module-stop bit. */
static int adc_available(unsigned side)
{
    if (side > 1u) return 0;
    if (sampler_active && side == sampling_band) return 1;
    if (REG8(adc_route(side)) || (REG8(IER0C) & adc_enable(side))) return 0;
    if (side && ((REG32(MSTPCRA) & MSTPA23) || (REG8(AD0_IPR) & 0x0fu) ||
                 (REG8(AD0_ADCSR) & 0x60u) || (REG8(AD0_ADCSR + 1u) & 0xf3u)))
        return 0;
    return 1;
}

static inline __attribute__((always_inline)) int sampler_prepare(unsigned side)
{
    if (sampler_active) hw_stop(0);
    if (!adc_available(side)) return 0;
    if (REG8(ISELR030) || (REG8(IER03) & 0x40u) ||
        (REG16(CMSTR1) & 1u) || (REG8(D2C + 7) & 1u) || (REG8(D3C + 7) & 1u))
        return 0;
    if (side) ad0_idle_channel = REG8(AD0_ADCSR) & 0x0fu;
    return 1;
}

static inline __attribute__((always_inline)) void sampler_program(unsigned side, unsigned fast,
        uint32_t *last_count, uint16_t *read_index, uint16_t *pending)
{
    uint32_t psw;

    /* DMAC2: ADC result (16-bit, fixed) -> ring (plus), reload all three */
    REG32(D2 + 0xC) = 0x00010100u;          /* SZSEL=16, DMOD=plus, SMOD=fixed */
    REG32(D2 + 0x0) = adc_data(side); REG32(D2R + 0x0) = adc_data(side);
    REG32(D2 + 0x4) = RING_ADDR;  REG32(D2R + 0x4) = RING_ADDR;
    REG32(D2 + 0x8) = RING_N * 2u; REG32(D2R + 0x8) = RING_N * 2u;
    REG32(D2C + 0) = 0x00000700u | adc_trigger(side); /* BRLOD|SRLOD|DRLOD */
    REG8(D2C + 4) = 1;                      /* DSCLR */
    REG8(D2C + 5) = 0;                      /* ECLR=0: keep DEN at block end */
    REG8(D2C + 6) = 0;                      /* DREQ=0 */

    /* DMAC3: rxblk.adcsr (8-bit, fixed) -> ADC control (fixed) */
    REG32(D3 + 0xC) = 0x00000000u;
    REG32(D3 + 0x0) = SAMPLER_COMMAND_ADDR; REG32(D3R + 0x0) = SAMPLER_COMMAND_ADDR;
    REG32(D3 + 0x4) = adc_csr(side);   REG32(D3R + 0x4) = adc_csr(side);
    REG32(D3 + 0x8) = CBC3_MAX;        REG32(D3R + 0x8) = CBC3_MAX;
    REG32(D3C + 0) = 0x00000703u;           /* reloads, DCTG=CMI2 */
    REG8(D3C + 4) = 1;
    REG8(D3C + 5) = 0;
    REG8(D3C + 6) = 0;

    REG8(D2C + 7) = 1;                      /* DEN */
    REG8(D3C + 7) = 1;
    REG8(DMSCNT) = (uint8_t)(REG8(DMSCNT) | 1u);

    psw = irq_off();
    REG8(IR030) = 0;
    REG8(adc_request(side)) = 0;
    REG8(ISELR030) = 2;                     /* -> DMAC only; IPR stays 0 */
    REG8(adc_route(side)) = 2;
    REG8(IER03) = (uint8_t)(REG8(IER03) | 0x40u);
    REG8(IER0C) = (uint8_t)(REG8(IER0C) | adc_enable(side));
    REG32(MSTPCRA) &= ~MSTPA14;
    irq_restore(psw);

    REG16(CMCR2) = CMCR_VAL;
    /* Fast rate: PCLK / 8 / 160 = 38400 samples/s. */
    REG16(CMCOR2) = fast ? 159u : CMCOR_VAL;
    REG16(CMCNT2) = 0;
    REG16(CMSTR1) = (uint16_t)(REG16(CMSTR1) | 1u);

    *last_count = REG32(D3 + 0x8);
    *read_index = (uint16_t)((REG32(D2 + 0x4) - RING_ADDR) / 2u);
    *pending = 0;
}

/* Overlay only the fixed DMA command byte. The public receiver status
 * record owns the surrounding bytes and asserts this offset. */
struct sampler_control {
    uint8_t reserved[6], command;
};
#ifdef APRSRX_MMIO_TEST
#define SAMPLER_CONTROL ((volatile struct sampler_control *)(aprsrx_test_mmio + SAMPLER_COMMAND_ADDR - 6u))
#else
#define SAMPLER_CONTROL ((volatile struct sampler_control *)(SAMPLER_COMMAND_ADDR - 6u))
#endif

static inline __attribute__((always_inline)) int sampler_start(
        unsigned side, unsigned fast, uint32_t *last_count, uint16_t *read_index,
        uint16_t *pending, void (*profile_changed)(void), void (*reset_decoder)(void))
{
    if (!sampler_prepare(side)) return 0;
    if (sampling_band != side || sampling_fast != fast) profile_changed();
    sampling_band = (uint8_t)side;
    sampling_fast = (uint8_t)fast;
    SAMPLER_CONTROL->command = side ? ADCSR_B : ADCSR_A;
    sampler_program(side, fast, last_count, read_index, pending);
    reset_decoder();
    sampler_active = 1;
    return 1;
}

/* 0 = all ours, else a bit naming the first register stock changed */
static uint8_t hw_check(void)
{
    unsigned side = sampling_band;
    if (REG32(MSTPCRA) & MSTPA14) return 0x01;
    if (!sampler_active || !(REG16(CMSTR1) & 1u)) return 0x02;
    if ((REG16(CMCR2) & 0x43u) != CMCR_VAL) return 0x04;
    if (!(REG8(D2C + 7) & 1u) || !(REG8(D3C + 7) & 1u)) return 0x08;
    if (REG8(ISELR030) != 2 || REG8(adc_route(side)) != 2) return 0x10;
    if (!(REG8(IER03) & 0x40u) || !(REG8(IER0C) & adc_enable(side))) return 0x20;
    if (!(REG8(DMSCNT) & 1u)) return 0x40;
    if (side && ((REG32(MSTPCRA) & MSTPA23) || (REG8(AD0_IPR) & 0x0fu) ||
                 (REG8(AD0_ADCSR + 1u) & 0xf3u))) return 0x80;
    return 0;
}

/* Hardware really idle: no conversion trigger, neither DMA channel enabled. */
static int hw_stopped(void)
{
    return !(REG16(CMSTR1) & 1u) && !(REG8(D2C + 7) & 1u) && !(REG8(D3C + 7) & 1u);
}

#ifdef INTEGRATED_BUILD
/* A warm startup can stop CMT2 and clear BSS without resetting DMA.
 * Only reclaim the exact stopped-timer pair left by hw_start. Unknown
 * ownership or a running timer must still fail the coordinator stop. */
static void recover_sampler(void)
{
    uint32_t psw = irq_off();
    unsigned side = REG32(D2) == AD0_ADDRA;
    if (!(REG16(CMSTR1) & 1u) &&
        (REG8(D2C + 7) & 1u) && (REG8(D3C + 7) & 1u) &&
        REG32(D2C) == (0x700u | adc_trigger(side)) && REG32(D3C) == 0x703u &&
        REG32(D2) == adc_data(side) && REG32(D2R + 4) == RING_ADDR &&
        REG32(D3) == SAMPLER_COMMAND_ADDR && REG32(D3 + 4) == adc_csr(side) &&
        REG8(ISELR030) == 2u && REG8(adc_route(side)) == 2u) {
        sampling_band = (uint8_t)side;
        hw_stop(0);
    }
    irq_restore(psw);
}
#endif

static inline __attribute__((always_inline)) int sampler_release(
        uint16_t *pending, void (*reset_decoder)(void))
{
    if (sampler_active) {
        hw_stop(0);
        reset_decoder();
        *pending = 0;
    }
#ifdef INTEGRATED_BUILD
    else if (!hw_stopped()) recover_sampler();
#endif
    return hw_stopped();
}

/* One producer snapshot per service pass. The conversion writer can lag
 * the timer, so use its address for the readable extent and the timer count
 * only to detect lapping. The caller owns consumption and any replay. */
static inline int sampler_window(uint32_t *last_count, uint16_t *end, uint32_t *elapsed)
{
    uint32_t cda = REG32(D2 + 4), cbc = REG32(D3 + 8);
    if (cda < RING_ADDR || cda >= RING_ADDR + RING_N * 2u) return 0;
    *end = (uint16_t)((cda - RING_ADDR) / 2u);
    *elapsed = (*last_count - cbc) & CBC3_MAX;
    *last_count = cbc;
    return 1;
}

static inline int sampler_lapped(uint16_t pending, uint32_t elapsed)
{
    return (uint32_t)pending + elapsed >= RING_N - 32u;
}

static inline uint16_t sampler_distance(uint16_t start, uint16_t end)
{
    return (uint16_t)((end - start) & (RING_N - 1u));
}

static inline void sampler_hold(void)
{
    REG8(D2C + 7) = 0;
}

static inline uint16_t sampler_sample(uint16_t index)
{
    return (uint16_t)(RING[index] & 0x3ffu);
}
#endif
