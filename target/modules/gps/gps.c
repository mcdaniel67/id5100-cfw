/* RAM module: live GPS fix readout on the version page.
 *
 * PLAN-B Phase 1 item 1: decode the committed position container straight out
 * of MAIN RAM and draw it, plus the APRS transmit-inhibit verdict, so the
 * encode chain can be watched on the radio without a flash and without
 * keying anything. Representation, addresses and the predicate are
 * notes/GPS-LIVE.md and §5.
 *
 * Rows 4-6 of the version page (fff335d5: 9-byte header + 7 x 26); rows 0-3
 * keep the stock text, and row 1's "CPU M " label stays the page signature.
 *
 * Upload: tools/dbg.py load target/modules/build/gps.bin
 */
#include "../../platform/plat.h"

void page(uint8_t *buf, struct overlay *o);

MODULE_HEADER(1, page);

/* Stock RAM this module only ever reads (notes/GPS-LIVE.md). */
#define A_STATE   0x13909u      /* 0..3; 3 = valid fix (FUN_fff2289d) */
#define A_MODE    0x13B7Eu      /* position mode 0..3 (FUN_fff36f27) */
#define A_AGE_S   0x13B7Fu      /* age slot, 0xFF = none (FUN_fff23d6c) */
#define A_AGE_B   0x13B80u      /* age bound, 0xFFFF = none */
#define A_LAT     0x13B8Au      /* 12-byte record committed by FUN_fff2d0a6 */
#define A_LON     0x13B8Eu
#define A_AUX     0x13B92u      /* 0x7FFFFFFF = invalid */

#define AUX_NONE  0x7FFFFFFFu

/* No-fix policy (notes/GPS-LIVE.md): 0 = a measured fix is required
 * (default), 1 = with no fix, beacon the configured position. The production
 * home is the settings store (PLAN-B 2.2); here it is a live-pokeable byte,
 * and its address is printed by the build for `dbg.py poke <addr> 01`. A
 * reset, a reload or `poke <addr> 00` restores the default. Note that the
 * beacon hook must compare the record with the persisted MY POSITION setting
 * before honoring this: the byte is the operator's intent, not proof. */
uint8_t no_fix_policy;

struct fix {
    uint8_t  state;
    uint8_t  mode;
    uint8_t  age_slot;
    uint16_t age_bound;
    uint8_t  lat[4];
    uint8_t  lon[4];
    uint32_t aux;
};

#ifdef MODULE_HOST_TEST
/* Host test: the same addresses live in a flat fake, so the test plays the
 * writer instead of dereferencing a PC address. */
#define HOST_LO A_STATE
#define HOST_HI 0x13B96u
static uint8_t host_ram[HOST_HI - HOST_LO];

static uint8_t rd(uint32_t addr)
{
    return (addr >= HOST_LO && addr < HOST_HI) ? host_ram[addr - HOST_LO] : 0u;
}

void gps_host_clear(void)
{
    unsigned i;
    for (i = 0; i < sizeof host_ram; i++) host_ram[i] = 0;
}

void gps_host_poke(uint32_t addr, uint8_t val)
{
    if (addr >= HOST_LO && addr < HOST_HI) host_ram[addr - HOST_LO] = val;
}
#else
static uint8_t rd(uint32_t addr)
{
    return *(const volatile uint8_t *)addr;
}
#endif

static uint16_t rd16(uint32_t addr)
{
    return (uint16_t)(((unsigned)rd(addr) << 8) | rd(addr + 1u));
}

static uint32_t rd32(uint32_t addr)
{
    return ((uint32_t)rd(addr) << 24) | ((uint32_t)rd(addr + 1u) << 16) |
           ((uint32_t)rd(addr + 2u) << 8) | rd(addr + 3u);
}

static void snapshot(struct fix *f)
{
    unsigned i;
    f->state = rd(A_STATE);
    f->mode = rd(A_MODE);
    f->age_slot = rd(A_AGE_S);
    f->age_bound = rd16(A_AGE_B);
    for (i = 0; i < 4; i++) {
        f->lat[i] = rd(A_LAT + i);
        f->lon[i] = rd(A_LON + i);
    }
    f->aux = rd32(A_AUX);
}

/* A container decodes when the hemisphere byte is the one this field uses,
 * the degree byte is in range and the big-endian minute word is a real
 * fraction of a degree (< 60.000'). FUN_fff85646/fFUN_fff856ad assume all
 * three; the checks keep garbage off the screen and out of the verdict. */
static int coord_ok(const uint8_t *c, unsigned maxdeg, char pos, char neg)
{
    unsigned min = ((unsigned)c[1] << 8) | c[2];
    if (c[3] != (uint8_t)pos && c[3] != (uint8_t)neg) return 0;
    if ((unsigned)c[0] > maxdeg) return 0;
    return min < 60000u;
}

/* dd[ d]mm.mmm0H -- the shape stock's own formatter emits (1/1000' stored,
 * padded to four decimals). width is 10 for latitude, 11 for longitude. */
static void coord_text(const uint8_t *c, unsigned maxdeg, char pos, char neg,
                       unsigned width, uint8_t *out)
{
    unsigned i, d, nd = width - 8u, deg = c[0];
    unsigned min = ((unsigned)c[1] << 8) | c[2];
    unsigned mh = min / 1000u, ml = min % 1000u;

    if (!coord_ok(c, maxdeg, pos, neg)) {
        for (i = 0; i < width; i++) out[i] = '-';
        return;
    }
    for (d = nd; d-- > 0;) {                 /* degrees, zero padded */
        out[d] = (uint8_t)('0' + deg % 10u);
        deg /= 10u;
    }
    i = nd;
    out[i++] = (uint8_t)('0' + mh / 10u);
    out[i++] = (uint8_t)('0' + mh % 10u);
    out[i++] = '.';
    out[i++] = (uint8_t)('0' + ml / 100u);
    out[i++] = (uint8_t)('0' + (ml / 10u) % 10u);
    out[i++] = (uint8_t)('0' + ml % 10u);
    out[i++] = '0';                          /* stock pads a fourth decimal */
    out[i++] = c[3];
}

/* notes/GPS-LIVE.md, both tiers. 0 = a beacon may key the transmitter;
 * every other value is one failed clause, so the screen says why. */
static unsigned container_reasons(const struct fix *f)
{
    /* No policy may waive these: the record must be a real position. */
    unsigned n = 0;
    if (!coord_ok(f->lat, 90, 'N', 'S') ||
        !coord_ok(f->lon, 180, 'E', 'W')) n++;
    if (f->aux == AUX_NONE) n++;
    return n;
}

/* Signals that no *measured* fix stands behind the container: the state byte,
 * and (strict tier) the mode and the age sentinels. */
static unsigned fix_reasons(const struct fix *f)
{
    unsigned n = 0;
    if (f->state != 3) n++;
    if (f->mode != 2 && f->mode != 3) n++;
    if (f->age_slot == 0xFF || f->age_bound == 0xFFFF) n++;
    return n;
}

static void put(uint8_t *row, unsigned *x, char c)
{
    if (*x < PAGE_COLS) row[(*x)++] = (uint8_t)c;
}

static void put_hex(uint8_t *row, unsigned *x, uint32_t v, unsigned digits)
{
    static const char hex[] = "0123456789ABCDEF";
    while (digits--) put(row, x, hex[(v >> (digits * 4u)) & 0xFu]);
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
    struct fix f;
    unsigned i, x, n;

    (void)o;
    for (i = 0; i < 5; i++)                     /* only the version page */
        if (l1[i] != (uint8_t)sig[i]) return;

    snapshot(&f);

    /* row 4: the raw validity bytes and the beacon verdict */
    row = buf + PAGE_HDR + 4u * PAGE_COLS;
    blank(row);
    x = 0;
    put(row, &x, 'S');
    put_hex(row, &x, f.state, 1);
    put(row, &x, ' ');
    put(row, &x, 'M');
    put_hex(row, &x, f.mode, 1);
    put(row, &x, ' ');
    put_hex(row, &x, f.age_slot, 2);
    put(row, &x, ' ');
    put_hex(row, &x, f.age_bound, 4);
    put(row, &x, ' ');
    {
        unsigned bad = container_reasons(&f);
        unsigned nofix = fix_reasons(&f);
        const char *word = "BEACON OK";

        n = 0;
        if (bad) {
            word = "INHIBIT ";
            n = bad + nofix;
        } else if (nofix && no_fix_policy == 0) {
            word = "INHIBIT ";
            n = nofix;
        } else if (nofix) {
            word = "MANUAL OK";           /* operator opted in, no fix */
        }
        for (i = 0; word[i]; i++) put(row, &x, word[i]);
        if (n) put(row, &x, (char)('0' + (n > 9u ? 9u : n)));
    }

    /* row 5: latitude and longitude as the radio itself would print them */
    row = buf + PAGE_HDR + 5u * PAGE_COLS;
    blank(row);
    coord_text(f.lat, 90, 'N', 'S', 10, row);
    row[10] = ' ';
    coord_text(f.lon, 180, 'E', 'W', 11, row + 11);

    /* row 6: the 12-byte record verbatim, to line up with a PC peek */
    row = buf + PAGE_HDR + 6u * PAGE_COLS;
    blank(row);
    x = 0;
    for (i = 0; i < 4; i++) put_hex(row, &x, f.lat[i], 2);
    put(row, &x, ' ');
    for (i = 0; i < 4; i++) put_hex(row, &x, f.lon[i], 2);
    put(row, &x, ' ');
    put_hex(row, &x, f.aux, 8);
}

#ifdef MODULE_HOST_TEST
/* The shared 200k-frame test calls this once per frame; walk the cases so
 * every branch of the renderer runs under ASan (test_modules.c, weak decl). */
void test_hooks(unsigned frame)
{
    static const uint8_t lat[4] = { 0x2F, 0x41, 0xDC, 0x4E };   /* 47 16.860N */
    static const uint8_t lon[4] = { 0x7A, 0x4F, 0xBA, 0x57 };   /* 122 20.410W */
    unsigned v = (frame / 1000u) % 5u, i;

    if (frame && v == ((frame - 1u) / 1000u) % 5u) return;   /* same variant */

    gps_host_clear();
    switch (v) {
    case 1:                                  /* the beacon-allowed case */
        gps_host_poke(A_STATE, 3);
        gps_host_poke(A_MODE, 2);
        gps_host_poke(A_AGE_S, 0x12);
        gps_host_poke(A_AGE_B + 1u, 0x30);
        break;
    case 2:                                  /* valid fix, aux rejected */
        gps_host_poke(A_STATE, 3);
        gps_host_poke(A_MODE, 3);
        gps_host_poke(A_AUX, 0x7F);
        for (i = 1; i < 4; i++) gps_host_poke(A_AUX + i, 0xFF);
        break;
    case 3:                                  /* garbage everywhere */
        gps_host_poke(A_STATE, 0xFF);
        gps_host_poke(A_MODE, 0xFF);
        for (i = 0; i < 12; i++) gps_host_poke(A_LAT + i, 0xFF);
        break;
    case 4:                                  /* zeroed init record */
        break;
    default:                                 /* what the radio holds now */
        gps_host_poke(A_STATE, 1);
        gps_host_poke(A_AGE_S, 0xFF);
        gps_host_poke(A_AGE_B, 0xFF);
        gps_host_poke(A_AGE_B + 1u, 0xFF);
        gps_host_poke(A_AUX + 2u, 0x0E);      /* aux 0x00000EEC */
        gps_host_poke(A_AUX + 3u, 0xEC);
        break;
    }
    if (v <= 2)
        for (i = 0; i < 4; i++) {
            gps_host_poke(A_LAT + i, lat[i]);
            gps_host_poke(A_LON + i, lon[i]);
        }
    no_fix_policy = (uint8_t)(v == 0);   /* cover the opt-in verdict too */
}
#endif
