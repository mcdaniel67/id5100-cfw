/* RAM module: RX queue snoop (read-only).
 *
 * The DSP->MAIN audio queue lives in the external bus window at 0x0704FACx,
 * outside what dbg_may_read allows (on-chip RAM and I/O only). Module code has
 * no such policy, so this hook reads the queue and republishes the interesting
 * parts in its own data, where `tools/dbg.py peek` can see them.
 *
 * Nothing is written to stock memory. A power-cycle unloads the module.
 * Background: notes/APRS-RX.md §4/§5.
 *
 * Published (addresses printed by the build as _rxsnoop_*):
 *   _rxsnoop_cons/_prod/_lock   the descriptor trio
 *   _rxsnoop_delta              producer index movement since the last tick
 *   _rxsnoop_total              total producer movement seen (wraps)
 *   _rxsnoop_hdr[8][4]          flags+id+2 bytes for the last 8 slots
 *   _rxsnoop_payload[96]        first 96 payload bytes of the consumer slot
 *   _rxsnoop_mode/_id           DSP stream mode (0x17084) and commanded id (0x16F2B)
 *
 * Upload: tools/dbg.py load target/modules/build/rxsnoop.bin
 */
#include "../../platform/plat.h"

void page(uint8_t *buf, struct overlay *o);
void tick(void);

MODULE_HEADER_HOOKS(1, page, tick);

#define Q_CONS    0x0704FACAu   /* consumer index */
#define Q_PROD    0x0704FACC    /* producer index */
#define Q_LOCK    0x0704FACEu
#define Q_SLOT    0x0704FACFu   /* slot base = Q_SLOT + idx*0xA4 */
#define Q_STRIDE  0xA4u
#define Q_SLOTS   0x323u
#define Q_PAYLOAD 4u            /* payload starts at base+4 */

#define A_MODE    0x17084u
#define A_ID      0x16F2Bu

volatile uint8_t  rxsnoop_cons, rxsnoop_prod, rxsnoop_lock;
volatile uint8_t  rxsnoop_delta;
volatile uint16_t rxsnoop_total;
volatile uint16_t rxsnoop_pass;   /* ticks seen: proves the hook is alive */
volatile uint8_t  rxsnoop_hdr[8][4];
volatile uint8_t  rxsnoop_payload[96];
uint8_t rxsnoop_mode, rxsnoop_id;
uint8_t rxsnoop_go;              /* 0 = descriptors only; 1 = also copy payload */

static uint8_t last_prod;

#ifdef MODULE_HOST_TEST
static uint8_t rd8(uint32_t a) { (void)a; return 0u; }
static uint32_t now(void) { static uint32_t n; return n++; }
void host_poke(uint32_t a, uint8_t v) { (void)a; (void)v; }
#else
static uint8_t rd8(uint32_t a) __attribute__((noinline));
static uint8_t rd8(uint32_t a) { return *(const volatile uint8_t *)a; }
static uint32_t now(void) { return ((const struct plat_tick *)TICK_ADDR)->passes; }
#endif

void tick(void)
{
    uint8_t prod = rd8(Q_PROD);
    uint8_t cons = rd8(Q_CONS);
    unsigned i, k;

    rxsnoop_pass = (uint16_t)(rxsnoop_pass + 1u);
    rxsnoop_prod = prod;
    rxsnoop_cons = cons;
    rxsnoop_lock = rd8(Q_LOCK);
    rxsnoop_mode = rd8(A_MODE);
    rxsnoop_id = rd8(A_ID);

    rxsnoop_delta = (uint8_t)(prod - last_prod);
    if (rxsnoop_delta) rxsnoop_total = (uint16_t)(rxsnoop_total + rxsnoop_delta);
    last_prod = prod;

    /* header of the newest slots, so a fresh block shows its type id */
    for (i = 0; i < 8u; i++) {
        uint32_t base = Q_SLOT + (uint32_t)((prod + Q_SLOTS - 1u - i) % Q_SLOTS) * Q_STRIDE;
        for (k = 0; k < 4u; k++) rxsnoop_hdr[i][k] = rd8(base + k);
    }

    /* three 32-byte windows so the PC can tell which structure is live:
     *   [0..31]  0x0702E000  the descriptor FUN_fff0E1F4 writes
     *   [32..63] 0x0704FAC0  my slot-descriptor region
     *   [64..95] 0x0706FD38  the chunk buffer head
     * With go=1 the first window is replaced by the consumer slot's payload. */
    for (k = 0; k < 32u; k++) rxsnoop_payload[k] = rd8(0x0702E000u + k);
    for (k = 0; k < 32u; k++) rxsnoop_payload[32u + k] = rd8(0x0704FAC0u + k);
    for (k = 0; k < 32u; k++) rxsnoop_payload[64u + k] = rd8(0x0706FD38u + k);
    if (rxsnoop_go) {
        uint32_t base = Q_SLOT + (uint32_t)cons * Q_STRIDE + Q_PAYLOAD;
        for (k = 0; k < 32u; k++) rxsnoop_payload[k] = rd8(base + k);
    }
    (void)now();
}

static void blank(uint8_t *row)
{
    unsigned i;
    for (i = 0; i < PAGE_COLS; i++) row[i] = ' ';
}

static void hex(uint8_t *row, unsigned x, uint32_t v, unsigned digits)
{
    static const char h[] = "0123456789ABCDEF";
    while (digits-- && x < PAGE_COLS)
        row[x++] = (uint8_t)h[(v >> (digits * 4u)) & 0xFu];
}

void page(uint8_t *buf, struct overlay *o)
{
    static const char sig[] = "CPU M";
    const uint8_t *l1 = (const uint8_t *)buf + PAGE_HDR + PAGE_COLS + 7;
    uint8_t *row;
    unsigned i;

    (void)o;
    for (i = 0; i < 5; i++)
        if (l1[i] != (uint8_t)sig[i]) return;

    row = buf + PAGE_HDR + 4u * PAGE_COLS;
    blank(row);
    hex(row, 0, rxsnoop_cons, 3); row[3] = '>';
    hex(row, 4, rxsnoop_prod, 3); row[7] = ' ';
    row[8] = 'D'; hex(row, 9, rxsnoop_delta, 2);
    row[12] = ' ';
    row[13] = 'T'; hex(row, 14, rxsnoop_total, 4);
    row[18] = ' ';
    row[19] = 'L'; hex(row, 20, rxsnoop_lock, 1);

    row = buf + PAGE_HDR + 5u * PAGE_COLS;
    blank(row);
    row[0] = 'M'; hex(row, 1, rxsnoop_mode, 1);
    row[3] = 'I'; hex(row, 4, rxsnoop_id, 2);
    row[7] = ' ';
    for (i = 0; i < 6u; i++) {                    /* newest three headers */
        hex(row, 8 + i * 3u, rxsnoop_hdr[i][0], 2);
        row[8 + i * 3u + 2u] = ' ';
    }

    row = buf + PAGE_HDR + 6u * PAGE_COLS;
    blank(row);
    for (i = 0; i < PAGE_COLS && i < 96u; i++) {
        uint8_t c = rxsnoop_payload[i];
        row[i] = (c >= 32u && c < 127u) ? c : '.';
    }
}

#ifdef MODULE_HOST_TEST
void test_hooks(unsigned n) { (void)n; rxsnoop_go = (uint8_t)(n & 1u); }
#endif
