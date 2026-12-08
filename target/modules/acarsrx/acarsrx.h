#ifndef ID5100_ACARSRX_H
#define ID5100_ACARSRX_H
#include <stdint.h>
#include "../../acars/acars.h"

/* RX610 HW manual R01UH0032EJ0120 rev 1.20: CMT table 18.x (p.588), DTC 13.2,
 * vector/ISELR table 13.3; the rest matches target/modules/aprsrx/aprsrx.c. */
#define MSTPCRA    0x00080010u
#define MSTPA14    (1u << 14)          /* CMT unit 1 (CMT2/CMT3) */
#define MSTPA27    (1u << 27)          /* DTC (manual 8.x MSTPCRA table) */
#define CMSTR1     0x00088010u         /* bit0 CMT2 (aprsrx), bit1 CMT3 (ours) */
#define CMCR3      0x00088018u
#define CMCNT3     0x0008801Au
#define CMCOR3     0x0008801Cu
#define CMCR_VAL   0x0040u             /* CMIE, PCLK/8 */
#define CMCOR_VAL  639u                /* 49.152 MHz / 8 / 640 = 9600 Hz */
#define D2C        0x00082410u         /* aprsrx DMAC2 control; +7 = DEN */
#define D3C        0x00082418u
#define IR031      0x0008701Fu
#define IR100      0x00087064u
#define ISELR031   0x0008711Fu
#define ISELR100   0x00087164u
#define IER03      0x00087203u         /* bit7 = vector 31, CMI3 */
#define IER0C      0x0008720Cu         /* bit4 = vector 100, ADI2 */
#define DTCCR      0x00087400u
#define DTCVBR     0x00087404u
#define DTCADMOD   0x00087408u
#define DTCST      0x0008740Cu
#define AD2_ADDRD  0x00088086u
#define AD2_ADCSR  0x00088090u
#define ADCSR_VAL  0xE3u               /* as aprsrx: ADIE, ADST, CH3 = AN11 */
#define TX_PATH    0x00012422u
#define TX_KEY_B0  0x00000675u
#define TX_KEY_B1  0x00000695u
#define BAND_A_HZ  0x00000670u         /* band 0 operating frequency, Hz */
#define CLOCK_MAGIC_ADDR 0x0001C380u   /* integrated 10 ms clock (service/clock.h) */
#define CLOCK_MS   0x0001C384u
#define CLOCK_MAGIC 0x434c4b31u

#define ACARSRX_VECTOR_BASE 0x0001D000u
#define ACARSRX_RING 256u              /* DTC repeat maximum; 26.7 ms at 9600 Hz */
#define ACARSRX_BUDGET 96u             /* samples per tick, ~10x the arrival rate */
#define ACARSRX_GAP_MS 24u
#define ACARSRX_EQ_STAGES 2u
#define ACARSRX_EQ_A 23630             /* exp(-2*pi*500/9600) in Q15: AN11 ladder */
#define ACARSRX_MAGIC 0x41525831u      /* "ARX1" */
#define ACARSRX_MSGS 4u

enum {
    ACARSRX_RUNNING = 0, ACARSRX_WAIT_TX, ACARSRX_WAIT_APRS_RX, ACARSRX_WAIT_DTC_BUSY,
    ACARSRX_WAIT_LOST, ACARSRX_WAIT_HOST
};

/* Host-visible status (tools/acars/inradio.py); big-endian on MAIN. */
struct acarsrx_state {
    uint32_t magic;
    uint8_t ctl, eq_stages, reason, pad;
    int32_t eq_a;
    uint32_t ticks, starts, samples, frames, rejected, gaps, behind, lost, last_ms;
    uint16_t lvl_mean, lvl_dev, lvl_min, lvl_max;
    uint32_t messages;
};

struct acarsrx_msg { char flight[7], reg[8], label[3], text[26]; };

extern struct acarsrx_state acarsrx;
extern struct acarsrx_msg acarsrx_msgs[ACARSRX_MSGS];
void acarsrx_sink(void *ctx, const struct acars_msg *m);
void acarsrx_stop(void);
void tick(void);
#endif
