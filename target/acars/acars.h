/* ACARS (ARINC 618) receive: 2400 bps MSK on AM audio, integer only.
 *
 * Input is audio sampled at exactly ACARS_FS (four samples per bit). The same
 * code runs on the host (laptop audio, tests) and is written to fit MAIN later:
 * no floats, no allocation, bounded work per sample. See notes/ACARS.md. */
#ifndef ID5100_ACARS_H
#define ID5100_ACARS_H
#include <stdint.h>

#define ACARS_FS 9600u
#define ACARS_SPB 4u            /* samples per bit */
#define ACARS_TAPS 7u
#define ACARS_RAW_MAX 256u      /* SOH excluded: mode .. BCS */
#define ACARS_TEXT_MAX 220u
#ifndef ACARS_POOL
#define ACARS_POOL 3u            /* capture buffers shared by the 8 chains */
#endif

struct acars_msg {
    char mode, ack, block;
    char reg[8];                /* address with its leading '.', NUL terminated */
    char label[3];
    char msgno[5];              /* downlinks only */
    char flight[7];             /* downlinks only */
    char text[ACARS_TEXT_MAX + 1];
    uint8_t downlink;           /* block id 0-9 */
    uint8_t crc_ok;
    uint8_t parity_errors;
    uint8_t encoding;           /* which bit-recovery chain decoded it (diagnostic) */
};

/* One bit-recovery chain: frame sync, byte assembly, frame capture. */
struct acars_chain {
    uint32_t shift;
    uint16_t len;
    uint8_t state, invert, prev_tone, nbits, byte, etx_at, slot;
};

typedef void (*acars_sink)(void *ctx, const struct acars_msg *msg);

struct acars_rx {
    int32_t dc;                 /* DC tracker, input << 6 */
    int16_t hi[ACARS_TAPS], hq[ACARS_TAPS];
    int32_t pi, pq;             /* previous filtered sample */
    int32_t acc[ACARS_SPB];     /* discriminator integrators, one per bit phase */
    uint32_t n;                 /* samples processed */
    uint8_t hpos;
    /* [bit phase][0 = tone is the bit, 1 = tone change is the bit] */
    struct acars_chain ch[ACARS_SPB][2];
    uint32_t last_n;            /* duplicate suppression across chains */
    uint16_t last_crc, last_len;
    uint32_t frames, crc_bad, no_buffer;
    uint8_t pool[ACARS_POOL][ACARS_RAW_MAX];
    uint8_t pool_used;
    uint8_t emit_bad;           /* also deliver frames that fail the BCS */
    uint8_t eq_stages;          /* 0-2 inverse RC stages for a tilted audio path */
    int32_t eq_a;               /* Q15 pole, exp(-2*pi*fc/ACARS_FS); see acars_host.c */
    int32_t eq_prev[2];
    acars_sink sink;
    void *ctx;
};

void acars_init(struct acars_rx *, acars_sink, void *ctx);
void acars_sample(struct acars_rx *, int16_t sample);
uint16_t acars_crc(const uint8_t *data, unsigned len);

#endif
