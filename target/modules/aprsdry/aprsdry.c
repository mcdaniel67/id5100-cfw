/* RAM module: APRS dry run — build a real AX.25/APRS position frame from the
 * live fix block and stage it in RAM. Nothing is transmitted and no stock
 * function is called; the PC reads the bytes back and decodes them against
 * tools/aprs/reference.py, which is the project's golden model.
 *
 * Addressing matches tools/target/gen_fixed_beacon.py so the two frames are
 * comparable: NI7O-9 > AP5100 via WIDE1-1.
 *
 * Position: the committed container (notes/GPS-LIVE.md), hundredths of a
 * minute as APRS requires. Altitude comes from the aux word (tenths of a foot,
 * §7) and is emitted as /A= feet (APRS 1.0.1 chapter 6). The comment says NOFIX whenever the state
 * byte is not 3, i.e. whenever this is the configured position rather than a
 * measured fix (`GPS-LIVE.md`).
 *
 * Upload: tools/dbg.py load target/modules/build/aprsdry.bin
 */
#include "../../platform/plat.h"

void page(uint8_t *buf, struct overlay *o);
void tick(void);

MODULE_HEADER_HOOKS(1, page, tick);

#define A_STATE   0x13909u
#define A_MODE    0x13B7Eu
#define A_LAT     0x13B8Au
#define A_LON     0x13B8Eu
#define A_AUX     0x13B92u

#define AUX_NONE  0x7FFFFFFFu
#define FRAME_MAX 96u

#define CALL_SSID_BIT 0x60u
#define ADDR_LAST     0x01u
#define ADDR_H        0x80u

/* Published to the PC. volatile: nothing in the module reads them back. */
volatile uint8_t  aprsdry_frame[FRAME_MAX];
volatile uint8_t  aprsdry_len;
uint8_t aprsdry_builds;
uint8_t aprsdry_fix;            /* 1 when the state byte was 3 */
uint8_t aprsdry_alt_m;          /* metres, 0 = unavailable */
uint8_t aprsdry_lat[4];
uint8_t aprsdry_lon[4];
uint32_t aprsdry_aux;

static uint8_t  frame[FRAME_MAX];
static unsigned pos;

#ifdef MODULE_HOST_TEST
static uint8_t  host_ram[0x14000];
static uint32_t host_passes;

static uint8_t rd8(uint32_t addr)
{
    return (addr < sizeof host_ram) ? host_ram[addr] : 0u;
}

static uint32_t now(void) { return host_passes++; }

void host_poke(uint32_t addr, uint8_t val)
{
    if (addr < 0x14000u) host_ram[addr] = val;
}
#else
static uint8_t rd8(uint32_t addr) __attribute__((noinline));
static uint8_t rd8(uint32_t addr) { return *(const volatile uint8_t *)addr; }
static uint32_t now(void) { return ((const struct plat_tick *)TICK_ADDR)->passes; }
#endif

static void push(uint8_t v)
{
    if (pos < FRAME_MAX) frame[pos++] = v;
}

static void push_str(const char *s)
{
    while (*s) push((uint8_t)*s++);
}

static uint32_t pow10(unsigned n);
static uint32_t pow10(unsigned n)
{
    uint32_t v = 1;
    while (n--) v *= 10u;
    return v;
}

static void push_u(uint32_t v, unsigned digits)
{
    while (digits--) push((uint8_t)('0' + (v / pow10(digits)) % 10u));
}

/* "AP5100" etc. addr is the last two bytes: ssid byte per AX.25. */
static void push_call(const char *call, uint8_t ssid, uint8_t flags)
{
    const char *c = call;
    unsigned i;
    for (i = 0; i < 6; i++) push((uint8_t)((*c ? *c++ : ' ') << 1));
    push((uint8_t)(CALL_SSID_BIT | (flags & (ADDR_LAST | ADDR_H)) | (ssid << 1)));
}

/* CRC-16/X.25, reflected, appended little-endian (tools/aprs/reference.py). */
static uint16_t crc16_x25(const uint8_t *data, unsigned n)
{
    uint16_t crc = 0xFFFF;
    unsigned i, bit;
    for (i = 0; i < n; i++) {
        crc ^= data[i];
        for (bit = 0; bit < 8; bit++)
            crc = (uint16_t)((crc >> 1) ^ ((crc & 1u) ? 0x8408u : 0u));
    }
    return (uint16_t)(crc ^ 0xFFFFu);
}

/* Hundredths of a minute with a 60.00 carry, from thousandths. */
static void push_coord(const uint8_t *c, unsigned deg_digits, char pos_h,
                       char neg_h)
{
    unsigned milli = ((unsigned)c[1] << 8) | c[2];
    unsigned hun = (milli + 5u) / 10u;
    unsigned deg = c[0];
    char hemi = (c[3] == (uint8_t)pos_h) ? pos_h : neg_h;

    if (hun >= 6000u) { hun -= 6000u; deg++; }
    push_u(deg, deg_digits);
    push_u(hun / 100u, 2);
    push('.');
    push_u(hun % 100u, 2);
    push((uint8_t)hemi);
}

static int coord_ok(const uint8_t *c, unsigned maxdeg, char pos_h, char neg_h)
{
    unsigned milli = ((unsigned)c[1] << 8) | c[2];
    if (c[3] != (uint8_t)pos_h && c[3] != (uint8_t)neg_h) return 0;
    if ((unsigned)c[0] > maxdeg) return 0;
    return milli < 60000u;
}

/* Build the frame from the fix block. Returns 1 if it is a valid frame. */
static int build(void)
{
    uint8_t state = rd8(A_STATE);
    unsigned i, aux_ft;
    uint32_t aux;
    uint16_t fcs;

    for (i = 0; i < 4; i++) {
        aprsdry_lat[i] = rd8(A_LAT + i);
        aprsdry_lon[i] = rd8(A_LON + i);
    }
    aux = ((uint32_t)rd8(A_AUX) << 24) | ((uint32_t)rd8(A_AUX + 1u) << 16) |
          ((uint32_t)rd8(A_AUX + 2u) << 8) | rd8(A_AUX + 3u);
    aprsdry_aux = aux;
    aprsdry_fix = (state == 3u) ? 1u : 0u;

    /* The APRS comment altitude is feet, not metres. Keep the existing
     * diagnostic symbol in metres for readers that already inspect it. */
    aux_ft = 0;
    if (aux != AUX_NONE && aux < 50000u)
        aux_ft = (unsigned)((aux + 5u) / 10u);
    {
        unsigned metres = (aux_ft * 3048u + 5000u) / 10000u;
        aprsdry_alt_m = (uint8_t)(metres > 255u ? 255u : metres);
    }

    pos = 0;
    push_call("AP5100", 0, 0x00);            /* destination, C bit set below */
    push_call("NI7O", 9, 0x00);
    push_call("WIDE1", 1, ADDR_LAST);
    /* destination is a command: C=1 lives in its SSID byte */
    frame[6] |= ADDR_H;

    push(0x03u);                             /* UI control */
    push(0xF0u);                             /* no layer 3 */

    if (!coord_ok(aprsdry_lat, 90, 'N', 'S') ||
        !coord_ok(aprsdry_lon, 180, 'E', 'W')) {
        aprsdry_len = 0;
        return 0;
    }

    push('!');
    push_coord(aprsdry_lat, 2, 'N', 'S');
    push('/');                               /* primary symbol table */
    push_coord(aprsdry_lon, 3, 'E', 'W');
    push('>');                               /* symbol: car */
    if (aux != AUX_NONE && aux < 50000u) {
        push_str("/A=");
        push_u(aux_ft, 6);
    }
    push_str(" NI7O");
    if (!aprsdry_fix) push_str(" NOFIX");

    fcs = crc16_x25(frame, pos);
    push((uint8_t)(fcs & 0xFFu));
    push((uint8_t)(fcs >> 8));

    aprsdry_len = (uint8_t)pos;
    for (i = 0; i < FRAME_MAX; i++) aprsdry_frame[i] = (i < pos) ? frame[i] : 0u;
    return 1;
}

static uint32_t source_sig(void)
{
    uint32_t s = (uint32_t)rd8(A_STATE);
    unsigned i;
    for (i = 0; i < 4; i++)
        s = s * 31u + rd8(A_LAT + i) + rd8(A_LON + i) + rd8(A_AUX + i);
    return s;
}

void tick(void)
{
    static uint32_t prev;
    uint32_t s = source_sig();

    (void)now();
    if (s == prev) return;                   /* nothing changed: keep the frame */
    prev = s;
    build();
    aprsdry_builds++;
}

static void blank(uint8_t *row)
{
    unsigned i;
    for (i = 0; i < PAGE_COLS; i++) row[i] = ' ';
}

void page(uint8_t *buf, struct overlay *o)
{
    static const char sig[] = "CPU M";
    const uint8_t *l1 = (const uint8_t *)buf + PAGE_HDR + PAGE_COLS + 7;
    uint8_t *row;
    unsigned i, r;

    (void)o;
    for (i = 0; i < 5; i++)
        if (l1[i] != (uint8_t)sig[i]) return;

    /* rows 4-6: the frame as ASCII, 26 bytes per row */
    for (r = 0; r < 3; r++) {
        row = buf + PAGE_HDR + (4u + r) * PAGE_COLS;
        blank(row);
        for (i = 0; i < PAGE_COLS; i++) {
            unsigned k = r * PAGE_COLS + i;
            uint8_t ch = aprsdry_frame[k];
            if (k >= aprsdry_len) break;
            row[i] = (ch >= 32u && ch < 127u) ? ch : '.';
        }
    }
}

#ifdef MODULE_HOST_TEST
/* Walk the two comment shapes so both builds run under ASan. */
void test_hooks(unsigned n)
{
    unsigned v = (n / 2000u) % 2u;

    if (n && v == ((n - 1u) / 2000u) % 2u) return;
    /* live-ish record: 47 16.860N / 122 20.410W, aux 3820 */
    host_poke(A_STATE, v ? 3u : 1u);
    host_poke(A_LAT + 0u, 0x2Fu); host_poke(A_LAT + 1u, 0x41u);
    host_poke(A_LAT + 2u, 0xDCu); host_poke(A_LAT + 3u, (uint8_t)'N');
    host_poke(A_LON + 0u, 0x7Au); host_poke(A_LON + 1u, 0x4Fu);
    host_poke(A_LON + 2u, 0xBAu); host_poke(A_LON + 3u, (uint8_t)'W');
    host_poke(A_AUX + 1u, 0x00u); host_poke(A_AUX + 2u, 0x0Eu);
    host_poke(A_AUX + 3u, 0xECu);
}
#endif
